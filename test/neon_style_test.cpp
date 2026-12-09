// SPDX-License-Identifier: MIT
// Host-side spec tests for NeonStyle (SPEC.md「画面」).
// Build: c++ -std=c++17 -Wall -Wextra -Iinclude test/neon_style_test.cpp -o /tmp/nst && /tmp/nst

#include "NeonStyle.h"

#include <cstdio>
#include <cstdlib>

namespace {

int failures = 0;

#define EXPECT(cond)                                                      \
  do {                                                                    \
    if (!(cond)) {                                                        \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
      ++failures;                                                         \
    }                                                                     \
  } while (0)

using neon::Rgb;

int channelGap(const Rgb& a, const Rgb& b) {
  const int dr = std::abs(a.r - b.r);
  const int dg = std::abs(a.g - b.g);
  const int db = std::abs(a.b - b.b);
  return dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
}

void testRingHueIsSeamlessAndSmooth() {
  std::puts("the ring colour wraps without a seam and changes gradually");
  EXPECT(channelGap(neon::ringHue(-180.0f), neon::ringHue(180.0f)) <= 1);
  EXPECT(channelGap(neon::ringHue(0.0f), neon::ringHue(360.0f)) <= 1);
  for (int deg = -180; deg < 180; ++deg) {
    const Rgb a = neon::ringHue(static_cast<float>(deg));
    const Rgb b = neon::ringHue(static_cast<float>(deg + 1));
    EXPECT(channelGap(a, b) <= 6);
  }
}

void testRingHueVisitsCyanVioletMagenta() {
  std::puts("the ring colour passes through cyan, violet and magenta");
  bool cyan = false;
  bool magenta = false;
  for (int deg = -180; deg < 180; ++deg) {
    const Rgb c = neon::ringHue(static_cast<float>(deg));
    if (c.r < 40 && c.g > 200 && c.b > 200) cyan = true;
    if (c.r > 220 && c.g < 80 && c.b > 150) magenta = true;
  }
  EXPECT(cyan);
  EXPECT(magenta);
  // Order: cyan at 12 o'clock, violet a third of the way clockwise, then magenta.
  EXPECT(channelGap(neon::ringHue(-90.0f), neon::kCyan) <= 2);
  EXPECT(channelGap(neon::ringHue(30.0f), neon::kViolet) <= 2);
  EXPECT(channelGap(neon::ringHue(150.0f), neon::kMagenta) <= 2);
}

void testRingGlowPeaksOnBothEdgesOfTheBand() {
  std::puts("the glow peaks on the inner (186) and outer (226) edges and is dark inside");
  const float outer = neon::ringGlow(226.0f);
  const float inner = neon::ringGlow(186.0f);
  EXPECT(outer >= 0.95f);
  EXPECT(inner >= 0.6f);
  EXPECT(neon::ringGlow(206.0f) < inner);   // the band between is only faintly lit
  EXPECT(neon::ringGlow(206.0f) > 0.0f);
  EXPECT(neon::ringGlow(150.0f) < 0.02f);   // the centre stays black (AMOLED)
  EXPECT(neon::ringGlow(0.0f) == 0.0f);
  EXPECT(neon::ringGlow(226.0f) > neon::ringGlow(232.0f));
  for (int r = 187; r < 226; ++r) EXPECT(neon::ringGlow(static_cast<float>(r)) >= 0.07f);
}

void testShadeScalesAndWhitensTheCore() {
  std::puts("shade: 0 is black, mid is dimmed, above 1 whitens toward a hot core");
  const Rgb base{0, 200, 255};
  const Rgb off = neon::shade(base, 0.0f);
  EXPECT(off.r == 0 && off.g == 0 && off.b == 0);
  const Rgb half = neon::shade(base, 0.5f);
  EXPECT(half.g == 100 && std::abs(half.b - 127) <= 1);
  const Rgb hot = neon::shade(base, 2.0f);
  EXPECT(hot.r > 150 && hot.g == 255 && hot.b == 255);  // never overflows
  const Rgb neg = neon::shade(base, -1.0f);
  EXPECT(neg.g == 0);
}

void testCometFadesOutAfterRelease() {
  std::puts("the comet is full while scrolling and fades to nothing in 400 ms");
  EXPECT(neon::cometFade(0) == 1.0f);
  EXPECT(neon::cometFade(200) > 0.4f && neon::cometFade(200) < 0.6f);
  EXPECT(neon::cometFade(400) == 0.0f);
  EXPECT(neon::cometFade(100000) == 0.0f);
}

void testPulseIsPeriodicAndBounded() {
  std::puts("the voice pulse stays in [0,1] and repeats every 1.2 s");
  for (uint32_t t = 0; t < 3000; t += 7) {
    const float p = neon::pulse(t);
    EXPECT(p >= 0.0f && p <= 1.0f);
    EXPECT(std::abs(p - neon::pulse(t + neon::kPulsePeriodMs)) < 1e-4f);
  }
  EXPECT(neon::pulse(0) < neon::pulse(neon::kPulsePeriodMs / 2));
}

void testAnimationFramesAreRateLimited() {
  std::puts("animation frames are at most one per 16 ms (~60 fps), also across millis() wraparound");
  EXPECT(!neon::frameDue(1000, 1000 + 15));
  EXPECT(neon::frameDue(1000, 1000 + 16));
  const uint32_t nearWrap = 0xFFFFFFF0u;
  EXPECT(!neon::frameDue(nearWrap, nearWrap + 12));  // wraps to a small value
  EXPECT(neon::frameDue(nearWrap, nearWrap + 40));
}

void testSpinnerGoesRoundOnceEveryTwoSeconds() {
  std::puts("the pairing spinner turns clockwise once every 2 s");
  EXPECT(neon::spinnerAngleDeg(0) == -90.0f);  // starts at 12 o'clock
  EXPECT(std::abs(neon::spinnerAngleDeg(500) - 0.0f) < 0.01f);
  EXPECT(std::abs(neon::spinnerAngleDeg(2000) - (-90.0f)) < 0.01f);
}

void testIdleHintsAlternateEnglishAndJapanese() {
  std::puts("hints appear after 10 s idle, English first, swapping every 3.5 s; never when dimmed");
  const uint32_t act = 5000;
  EXPECT(neon::hintPhase(act + 9999, act, false) == neon::Hint::None);
  EXPECT(neon::hintPhase(act + 10000, act, false) == neon::Hint::English);
  EXPECT(neon::hintPhase(act + 13499, act, false) == neon::Hint::English);
  EXPECT(neon::hintPhase(act + 13500, act, false) == neon::Hint::Japanese);
  EXPECT(neon::hintPhase(act + 17000, act, false) == neon::Hint::English);
  EXPECT(neon::hintPhase(act + 20000, act, true) == neon::Hint::None);
  // millis() wraparound: activity just before the wrap.
  const uint32_t late = 0xFFFFF000u;
  EXPECT(neon::hintPhase(late + 10000, late, false) == neon::Hint::English);
}

void testBatteryArcSweepsWithCharge() {
  std::puts("the battery arc spans 50 deg at 100 %, scales with charge and clamps");
  EXPECT(neon::batterySweepDeg(100) == 50.0f);
  EXPECT(neon::batterySweepDeg(50) == 25.0f);
  EXPECT(neon::batterySweepDeg(0) == 0.0f);
  EXPECT(neon::batterySweepDeg(-1) == 0.0f);
  EXPECT(neon::batterySweepDeg(130) == 50.0f);
}

void testFrictionPipsGoFromCyanToMagenta() {
  std::puts("friction pips run from light (cyan, feather) to heavy (magenta, weight)");
  const Rgb light = neon::frictionPipColor(1);
  const Rgb heavy = neon::frictionPipColor(5);
  EXPECT(light.g > 200 && light.r < 60);
  EXPECT(heavy.r > 220 && heavy.g < 80);
  EXPECT(channelGap(neon::frictionPipColor(0), light) == 0);  // clamped
  EXPECT(channelGap(neon::frictionPipColor(6), heavy) == 0);
  EXPECT(channelGap(neon::frictionPipColor(3), neon::kViolet) <= 2);
}

void testBatteryLowAtFifteenPercent() {
  std::puts("the battery arc is amber at 15 % or less, not when the level is unknown");
  EXPECT(neon::batteryLow(15));
  EXPECT(neon::batteryLow(0));
  EXPECT(!neon::batteryLow(16));
  EXPECT(!neon::batteryLow(-1));
}

void testAngleDeltaTakesTheShortWayAcrossNineOClock() {
  std::puts("angle delta crosses the +-180 seam (9 o'clock) the short way");
  EXPECT(std::abs(neon::angleDelta(170.0f, -170.0f) - 20.0f) < 1e-3f);
  EXPECT(std::abs(neon::angleDelta(-170.0f, 170.0f) + 20.0f) < 1e-3f);
  EXPECT(std::abs(neon::angleDelta(10.0f, 40.0f) - 30.0f) < 1e-3f);
  EXPECT(std::abs(neon::angleDelta(0.0f, 720.0f)) < 1e-3f);
  const float half = neon::angleDelta(0.0f, 180.0f);
  EXPECT(half > 179.9f && half <= 180.0f);
}

bool covers(const neon::Rect& r, float x, float y) {
  return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1;
}

void testArcBoundsCoverTheArcAndStayTight() {
  std::puts("arc bounds cover every point of the arc, including across 3 o'clock, and stay small");
  const int cx = 234, cy = 234;
  struct Case { float a0, a1; };
  const Case cases[] = {{-50.0f, 10.0f}, {80.0f, 100.0f}, {170.0f, 200.0f}, {-100.0f, -80.0f}, {330.0f, 380.0f}};
  for (const Case& c : cases) {
    const neon::Rect b = neon::arcBounds(cx, cy, 183, 227, c.a0, c.a1);
    for (float a = c.a0; a <= c.a1; a += 0.5f) {
      for (float r = 183.0f; r <= 227.0f; r += 4.0f) {
        const float rad = a * 0.01745329f;
        EXPECT(covers(b, cx + r * std::cos(rad), cy + r * std::sin(rad)));
      }
    }
    // A short arc never needs more than a fraction of the 468x468 screen.
    EXPECT((b.x1 - b.x0) * (b.y1 - b.y0) < 468 * 468 / 4);
  }
  // Reversed angles mean the same arc.
  const neon::Rect fwd = neon::arcBounds(cx, cy, 183, 227, 10.0f, 50.0f);
  const neon::Rect rev = neon::arcBounds(cx, cy, 183, 227, 50.0f, 10.0f);
  EXPECT(fwd.x0 == rev.x0 && fwd.y0 == rev.y0 && fwd.x1 == rev.x1 && fwd.y1 == rev.y1);
}

void testRectsAreEvenAlignedAndClampedToTheScreen() {
  std::puts("dirty rects are even-aligned for the AMOLED, clamped to the screen, and unite");
  const neon::Rect r = neon::alignEven(neon::Rect{3, 5, 10, 11}, 468, 468);
  EXPECT(r.x0 == 2 && r.y0 == 4 && r.x1 == 10 && r.y1 == 12);
  const neon::Rect c = neon::alignEven(neon::Rect{-7, -1, 500, 470}, 468, 468);
  EXPECT(c.x0 == 0 && c.y0 == 0 && c.x1 == 468 && c.y1 == 468);
  const neon::Rect u = neon::unite(neon::Rect{10, 10, 20, 20}, neon::Rect{30, 5, 40, 15});
  EXPECT(u.x0 == 10 && u.y0 == 5 && u.x1 == 40 && u.y1 == 20);
  EXPECT(neon::isEmpty(neon::Rect{0, 0, 0, 0}));
  const neon::Rect e = neon::unite(neon::Rect{0, 0, 0, 0}, neon::Rect{30, 5, 40, 15});
  EXPECT(e.x0 == 30 && e.y0 == 5 && e.x1 == 40 && e.y1 == 15);  // empty is the identity
}

void testCometSpanCoversHaloAndTail() {
  std::puts("the comet spans its head halo (+-6 deg) and its 42 deg tail behind the motion");
  float a0 = 0, a1 = 0;
  neon::cometSpanDeg(100.0f, 1, a0, a1);   // moving clockwise: tail at smaller angles
  EXPECT(a0 <= 100.0f - 42.0f && a1 >= 106.0f);
  neon::cometSpanDeg(100.0f, -1, a0, a1);  // counter-clockwise: tail at larger angles
  EXPECT(a0 <= 94.0f && a1 >= 142.0f);
}

}  // namespace

int main() {
  testRingHueIsSeamlessAndSmooth();
  testRingHueVisitsCyanVioletMagenta();
  testRingGlowPeaksOnBothEdgesOfTheBand();
  testShadeScalesAndWhitensTheCore();
  testCometFadesOutAfterRelease();
  testPulseIsPeriodicAndBounded();
  testAnimationFramesAreRateLimited();
  testSpinnerGoesRoundOnceEveryTwoSeconds();
  testIdleHintsAlternateEnglishAndJapanese();
  testBatteryArcSweepsWithCharge();
  testFrictionPipsGoFromCyanToMagenta();
  testBatteryLowAtFifteenPercent();
  testAngleDeltaTakesTheShortWayAcrossNineOClock();
  testArcBoundsCoverTheArcAndStayTight();
  testRectsAreEvenAlignedAndClampedToTheScreen();
  testCometSpanCoversHaloAndTail();
  if (failures == 0) {
    std::puts("ALL PASS");
    return 0;
  }
  std::printf("%d FAILURE(S)\n", failures);
  return 1;
}
