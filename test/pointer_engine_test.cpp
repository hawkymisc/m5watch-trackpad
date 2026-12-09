// SPDX-License-Identifier: MIT
// Host-side spec tests for PointerEngine (SPEC.md「操作」).
// Build: c++ -std=c++17 -Wall -Wextra -Iinclude test/pointer_engine_test.cpp -o /tmp/pet && /tmp/pet

#include "PointerEngine.h"

#include <cmath>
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

using pointer::Engine;
using pointer::Mode;
using pointer::Output;

constexpr int kCx = 233;
constexpr int kCy = 233;
constexpr uint32_t kTick = 10;  // ms between loop iterations in these tests

struct Totals {
  long dx = 0;
  long dy = 0;
  long wheel = 0;
  int clicks = 0;
  int voiceDown = 0;
  int voiceUp = 0;
  int modeToggles = 0;
  int rimHolds = 0;
  int frictionChanges = 0;
  int nonZeroMotionFrames = 0;
};

void accumulate(Totals& t, const Output& o) {
  t.dx += o.dx;
  t.dy += o.dy;
  t.wheel += o.wheel;
  t.clicks += o.click ? 1 : 0;
  t.voiceDown += o.voiceDown ? 1 : 0;
  t.voiceUp += o.voiceUp ? 1 : 0;
  t.modeToggles += o.modeToggled ? 1 : 0;
  t.rimHolds += o.rimHold ? 1 : 0;
  t.frictionChanges += o.frictionChanged ? 1 : 0;
  if (o.dx != 0 || o.dy != 0) ++t.nonZeroMotionFrames;
}

// Holds the finger still at (x, y) from `now` for `durationMs`.
void hold(Engine& e, Totals& t, uint32_t& now, int x, int y, uint32_t durationMs) {
  for (uint32_t elapsed = 0; elapsed <= durationMs; elapsed += kTick) {
    accumulate(t, e.update(true, x, y, now));
    now += kTick;
  }
}

// Moves the finger linearly from (x0,y0) to (x1,y1) over `durationMs`.
void drag(Engine& e, Totals& t, uint32_t& now, int x0, int y0, int x1, int y1,
          uint32_t durationMs) {
  const int steps = static_cast<int>(durationMs / kTick);
  for (int i = 0; i <= steps; ++i) {
    const int x = x0 + (x1 - x0) * i / steps;
    const int y = y0 + (y1 - y0) * i / steps;
    accumulate(t, e.update(true, x, y, now));
    now += kTick;
  }
}

void release(Engine& e, Totals& t, uint32_t& now, uint32_t idleMs = 0) {
  for (uint32_t elapsed = 0; elapsed <= idleMs; elapsed += kTick) {
    accumulate(t, e.update(false, 0, 0, now));
    now += kTick;
  }
}

void testShortTapClicksOnce() {
  std::puts("short tap in the centre = one left click, no motion");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx, kCy, 100);
  release(e, t, now, 50);
  EXPECT(t.clicks == 1);
  EXPECT(t.dx == 0 && t.dy == 0);
  EXPECT(t.voiceDown == 0);
}

void testJitterWithinSlopStillClicks() {
  std::puts("jitter inside the slop does not move the cursor and still clicks");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx, kCy, kCx + 4, kCy - 3, 100);
  release(e, t, now, 50);
  EXPECT(t.clicks == 1);
  EXPECT(t.dx == 0 && t.dy == 0);
}

void testSlowTouchWithoutMoveIsNotAClick() {
  std::puts("a still touch longer than a tap but shorter than long-press does nothing");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx, kCy, 400);
  release(e, t, now, 50);
  EXPECT(t.clicks == 0);
  EXPECT(t.voiceDown == 0 && t.voiceUp == 0);
  EXPECT(t.modeToggles == 0);
}

void testDragMovesCursorInSameDirection() {
  std::puts("dragging right/down moves the cursor right/down at least 1:1, no click");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 60, kCy - 40, kCx + 60, kCy + 40, 300);
  release(e, t, now, 50);
  EXPECT(t.dx >= 120);
  EXPECT(t.dy >= 80);
  EXPECT(t.clicks == 0);
  // Direction ratio is preserved (within acceleration rounding).
  EXPECT(std::abs(t.dx * 2 - t.dy * 3) <= t.dx / 5 + 4);
}

void testFasterDragTravelsFurther() {
  std::puts("the same finger distance travels further when moved faster (acceleration)");
  Engine slow;
  Engine fast;
  Totals ts;
  Totals tf;
  uint32_t now = 1000;
  drag(slow, ts, now, kCx - 80, kCy, kCx + 80, kCy, 1600);
  release(slow, ts, now, 50);
  now = 1000;
  drag(fast, tf, now, kCx - 80, kCy, kCx + 80, kCy, 120);
  release(fast, tf, now, 50);
  EXPECT(tf.dx > ts.dx);
}

void testLargeJumpIsClampedAndCarried() {
  std::puts("a jump larger than one HID report is split over frames, not lost");
  pointer::Config c;
  c.accelPerPxPerMs = 0.0f;  // isolate clamping from acceleration
  c.gain = 1.0f;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  accumulate(t, e.update(true, kCx - 150, kCy, now));
  now += kTick;
  const Output first = e.update(true, kCx + 150, kCy, now);
  accumulate(t, first);
  now += kTick;
  EXPECT(first.dx == 127);
  hold(e, t, now, kCx + 150, kCy, 100);
  EXPECT(t.dx == 300);
}

void testLongPressCentreHoldsVoiceKey() {
  std::puts("long-press in the centre presses the voice key until release, no click");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx, kCy, 550);
  EXPECT(t.voiceDown == 0);
  EXPECT(!e.voiceActive());
  hold(e, t, now, kCx, kCy, 100);
  EXPECT(t.voiceDown == 1);
  EXPECT(e.voiceActive());
  // Moving while dictating must not move the cursor.
  drag(e, t, now, kCx, kCy, kCx + 80, kCy, 200);
  hold(e, t, now, kCx + 80, kCy, 3000);
  EXPECT(t.voiceDown == 1);
  EXPECT(t.dx == 0);
  release(e, t, now, 50);
  EXPECT(t.voiceUp == 1);
  EXPECT(!e.voiceActive());
  EXPECT(t.clicks == 0);
}

void testLongPressRimTogglesMode() {
  std::puts("long-press on the rim toggles trackpad/trackball, no voice");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  EXPECT(e.mode() == Mode::Trackpad);
  hold(e, t, now, kCx + 210, kCy, 700);
  release(e, t, now, 50);
  EXPECT(t.modeToggles == 1);
  EXPECT(e.mode() == Mode::Trackball);
  EXPECT(t.voiceDown == 0);
  EXPECT(t.clicks == 0);
  hold(e, t, now, kCx, kCy - 210, 700);
  release(e, t, now, 50);
  EXPECT(e.mode() == Mode::Trackpad);
}

void testRimCircleScrolls() {
  std::puts("tracing the rim clockwise scrolls down; counter-clockwise scrolls up");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  const double r = 205.0;
  const double pi = std::acos(-1.0);
  // Clockwise on screen (y grows downward): from 12 o'clock to 3 o'clock.
  for (int deg = -90; deg <= 0; deg += 3) {
    const double a = deg * pi / 180.0;
    accumulate(t, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                           kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  release(e, t, now, 50);
  EXPECT(t.wheel == -18);  // 90 deg / 5 deg per notch
  EXPECT(t.dx == 0 && t.dy == 0);
  EXPECT(t.clicks == 0);

  Totals up;
  for (int deg = 0; deg >= -90; deg -= 3) {
    const double a = deg * pi / 180.0;
    accumulate(up, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                            kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  release(e, up, now, 50);
  EXPECT(up.wheel == 18);  // 90 deg / 5 deg per notch
}

void testTrackballFlickGlidesAndStops() {
  std::puts("trackball mode: a flick keeps the cursor gliding, then it stops");
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  Totals during;
  uint32_t now = 1000;
  drag(e, during, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  Totals after;
  release(e, after, now, 200);
  EXPECT(e.gliding());
  EXPECT(after.dx > 20);
  release(e, after, now, 5000);
  EXPECT(!e.gliding());
  const long settled = after.dx;
  release(e, after, now, 500);
  EXPECT(after.dx == settled);
  EXPECT(after.clicks == 0);
}

void testTrackpadFlickDoesNotGlide() {
  std::puts("trackpad mode: the cursor stops when the finger lifts");
  Engine e;
  Totals during;
  uint32_t now = 1000;
  drag(e, during, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  Totals after;
  release(e, after, now, 500);
  EXPECT(!e.gliding());
  EXPECT(after.dx == 0);
}

void testPauseBeforeLiftDoesNotGlide() {
  std::puts("trackball mode: stopping the finger before lifting gives no glide");
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  hold(e, t, now, kCx + 80, kCy, 150);
  Totals after;
  release(e, after, now, 300);
  EXPECT(!e.gliding());
  EXPECT(after.dx == 0);
}

void testTouchCatchesGlideWithoutClick() {
  std::puts("trackball mode: touching while gliding stops it and is not a click");
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  release(e, t, now, 100);
  EXPECT(e.gliding());
  Totals caught;
  hold(e, caught, now, kCx, kCy, 80);
  EXPECT(!e.gliding());
  release(e, caught, now, 300);
  EXPECT(caught.clicks == 0);
  EXPECT(caught.dx == 0);
  // The next ordinary tap clicks again.
  Totals next;
  hold(e, next, now, kCx, kCy, 80);
  release(e, next, now, 50);
  EXPECT(next.clicks == 1);
}

void testReleaseResetsForNextGesture() {
  std::puts("after a drag the next short tap still clicks");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 60, kCy, kCx + 60, kCy, 200);
  release(e, t, now, 50);
  Totals tap;
  hold(e, tap, now, kCx, kCy, 60);
  release(e, tap, now, 50);
  EXPECT(tap.clicks == 1);
  EXPECT(tap.dx == 0);
}


void testOneFrameDropoutDoesNotEndVoiceOrClick() {
  std::puts("a one-frame touch dropout keeps dictation going and is not a click");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx, kCy, 700);
  EXPECT(t.voiceDown == 1);
  accumulate(t, e.update(false, 0, 0, now));  // controller misses one frame
  now += kTick;
  hold(e, t, now, kCx, kCy, 100);
  EXPECT(t.voiceUp == 0);
  EXPECT(e.voiceActive());
  release(e, t, now, 60);
  EXPECT(t.voiceUp == 1);
  EXPECT(t.clicks == 0);
}

void testOneFrameDropoutDoesNotSplitDrag() {
  std::puts("a one-frame dropout during a drag neither clicks nor starts a glide");
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 80, kCy, kCx, kCy, 80);
  accumulate(t, e.update(false, 0, 0, now));
  now += kTick;
  EXPECT(!e.gliding());
  hold(e, t, now, kCx, kCy, 150);
  release(e, t, now, 300);
  EXPECT(!e.gliding());
  EXPECT(t.clicks == 0);
}

void testCarryDoesNotLeakIntoNextGesture() {
  std::puts("motion left over from a lifted gesture is not sent during the next tap");
  pointer::Config c;
  c.accelPerPxPerMs = 0.0f;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  accumulate(t, e.update(true, kCx - 150, kCy, now));
  now += kTick;
  accumulate(t, e.update(true, kCx + 150, kCy, now));  // 300 px: 127 now, rest carried
  now += kTick;
  release(e, t, now, 50);  // lift; the clamped remainder is still delivered
  EXPECT(t.dx == 300);
  Totals tap;
  hold(e, tap, now, kCx, kCy, 60);
  release(e, tap, now, 50);
  EXPECT(tap.dx == 0);
  EXPECT(tap.clicks == 1);
}

void testStraightSwipeFromRimMovesCursor() {
  std::puts("a straight swipe that starts on the rim moves the cursor instead of scrolling");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 200, kCy, kCx + 40, kCy, 240);
  release(e, t, now, 50);
  EXPECT(t.wheel == 0);
  EXPECT(t.dx >= 200);
}

void testRimBoundary() {
  std::puts("radius 185 is rim (long-press toggles mode); 184 is centre (voice)");
  Engine rim;
  Totals tr;
  uint32_t now = 1000;
  hold(rim, tr, now, kCx + 185, kCy, 700);
  release(rim, tr, now, 50);
  EXPECT(tr.modeToggles == 1 && tr.voiceDown == 0);
  Engine centre;
  Totals tc;
  hold(centre, tc, now, kCx + 184, kCy, 700);
  release(centre, tc, now, 50);
  EXPECT(tc.voiceDown == 1 && tc.modeToggles == 0);
}

void testRimFingerWobbleDoesNotRockTheWheel() {
  std::puts("a finger resting on the rim right after a notch does not send +1/-1 back and forth");
  Engine e;
  uint32_t now = 1000;
  const double r = 205.0;
  const double pi = std::acos(-1.0);
  auto at = [&](double deg) {
    const double a = deg * pi / 180.0;
    return e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                    kCy + static_cast<int>(std::lround(r * std::sin(a))), now);
  };
  // Clockwise (wheel down) to just past a notch boundary, so the leftover sits
  // near the opposite boundary: the worst place for a wobbling finger to rest.
  long down = 0;
  for (double deg = -90.0; deg <= -72.0; deg += 2.0) {
    down += at(deg).wheel;
    now += kTick;
  }
  EXPECT(down < 0);
  long up = 0;
  long back = 0;
  for (int i = 0; i < 20; ++i) {
    const int w1 = at(-73.0).wheel;  // the finger rocks about 1 deg (3-4 px)
    now += kTick;
    const int w2 = at(-72.0).wheel;
    now += kTick;
    if (w1 > 0 || w2 > 0) ++up;
    back += w1 + w2;
  }
  EXPECT(up == 0);
  EXPECT(back == 0);
}

void testRimScrollReversesAfterAClearTurnBack() {
  std::puts("turning back on the rim still scrolls the other way once it is more than a wobble");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  const double r = 205.0;
  const double pi = std::acos(-1.0);
  for (int deg = -90; deg <= -60; deg += 2) {
    const double a = deg * pi / 180.0;
    accumulate(t, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                           kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  const long afterDown = t.wheel;
  for (int deg = -60; deg >= -80; deg -= 2) {
    const double a = deg * pi / 180.0;
    accumulate(t, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                           kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  release(e, t, now, 50);
  EXPECT(afterDown == -6);         // 30 deg down
  EXPECT(t.wheel - afterDown >= 3);  // 20 deg back up: at least 3 of the 4 notches
}

void testRimScrollAcrossSeam() {
  std::puts("tracing the rim across the 9 o'clock seam scrolls like anywhere else");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  const double r = 205.0;
  const double pi = std::acos(-1.0);
  for (int deg = 150; deg <= 210; deg += 3) {  // clockwise through 180 deg
    const double a = deg * pi / 180.0;
    accumulate(t, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                           kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  release(e, t, now, 50);
  EXPECT(t.wheel == -12);  // 60 deg / 5 deg per notch
  EXPECT(t.dx == 0 && t.dy == 0);
}

void testMillisWraparound() {
  std::puts("tap, long-press and glide work across millis() wraparound");
  Engine tapE;
  Totals tap;
  uint32_t now = 0xFFFFFFFFu - 40;
  hold(tapE, tap, now, kCx, kCy, 100);
  release(tapE, tap, now, 50);
  EXPECT(tap.clicks == 1);

  Engine lp;
  Totals tl;
  now = 0xFFFFFFFFu - 300;
  hold(lp, tl, now, kCx, kCy, 700);
  release(lp, tl, now, 50);
  EXPECT(tl.voiceDown == 1 && tl.voiceUp == 1 && tl.clicks == 0);

  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine g(c);
  Totals tg;
  now = 0xFFFFFFFFu - 50;
  drag(g, tg, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  Totals after;
  release(g, after, now, 200);
  EXPECT(g.gliding());
  EXPECT(after.dx > 20);
}

void testStalledLoopDoesNotJumpGlide() {
  std::puts("a long gap between frames does not fling the gliding cursor");
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  release(e, t, now, 60);
  EXPECT(e.gliding());
  now += 2000;  // loop stalled for 2 s
  Totals after;
  accumulate(after, e.update(false, 0, 0, now));
  release(e, after, now, 30);
  EXPECT(std::abs(after.dx) <= 40);
}

// Holds the finger at (x, y) for `durationMs` while it wobbles by +-amp px.
void wobble(Engine& e, Totals& t, uint32_t& now, int x, int y, int amp, uint32_t durationMs) {
  int i = 0;
  for (uint32_t elapsed = 0; elapsed <= durationMs; elapsed += kTick, ++i) {
    const int ox = (i % 4 == 0) ? amp : (i % 4 == 2 ? -amp : 0);
    const int oy = (i % 4 == 1) ? amp : (i % 4 == 3 ? -amp : 0);
    accumulate(t, e.update(true, x + ox, y + oy, now));
    now += kTick;
  }
}

void testCentreLongPressToleratesFingerWobble() {
  std::puts("centre long-press still starts voice when the finger wobbles 14 px");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  wobble(e, t, now, kCx + 60, kCy - 40, 7, 700);  // 7 px each way = 14 px span
  EXPECT(t.voiceDown == 1);
  EXPECT(t.dx == 0 && t.dy == 0);
  release(e, t, now, 50);
  EXPECT(t.voiceUp == 1);
}

void testFrictionLevelDefaultsAndClamps() {
  std::puts("friction level starts at 3 and stays within 1..5");
  Engine e;
  EXPECT(e.frictionLevel() == 3);
  e.setFrictionLevel(0);
  EXPECT(e.frictionLevel() == 1);
  e.setFrictionLevel(9);
  EXPECT(e.frictionLevel() == 5);
}

long glideDistance(int level, uint32_t& stopAfterMs) {
  pointer::Config c;
  c.startMode = Mode::Trackball;
  Engine e(c);
  e.setFrictionLevel(level);
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 80, kCy, kCx + 80, kCy, 100);
  Totals after;
  const uint32_t liftAt = now;
  while (now - liftAt < 20000) {
    accumulate(after, e.update(false, 0, 0, now));
    now += kTick;
    if (now - liftAt > 100 && !e.gliding()) break;
  }
  stopAfterMs = now - liftAt;
  return after.dx;
}

void testHeavierFrictionStopsGlideSooner() {
  std::puts("the same flick glides shorter and stops sooner at heavier friction");
  uint32_t lightMs = 0, midMs = 0, heavyMs = 0;
  const long light = glideDistance(1, lightMs);
  const long mid = glideDistance(3, midMs);
  const long heavy = glideDistance(5, heavyMs);
  EXPECT(light > mid && mid > heavy && heavy > 0);
  EXPECT(lightMs > midMs && midMs > heavyMs);
  EXPECT(heavyMs < 1000);  // heavy: well under a second
  EXPECT(midMs < 2500);    // default must not feel frictionless (user report 2026-12-07)
}

void testRimHoldTraceUpMakesFrictionLighter() {
  std::puts("rim long-press then tracing up lightens friction, no mode toggle/scroll/motion");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx + 205, kCy, 700);
  EXPECT(t.rimHolds == 1);
  EXPECT(t.modeToggles == 0);  // not yet: the user may still trace
  drag(e, t, now, kCx + 205, kCy, kCx + 205, kCy - 50, 300);  // 50 px up = 2 steps of 20
  EXPECT(e.frictionLevel() == 1);
  EXPECT(t.frictionChanges == 2);
  release(e, t, now, 50);
  EXPECT(t.modeToggles == 0);
  EXPECT(e.mode() == Mode::Trackpad);
  EXPECT(t.wheel == 0 && t.dx == 0 && t.dy == 0 && t.clicks == 0);
}

void testRimHoldTraceDownMakesFrictionHeavierAndClamps() {
  std::puts("rim long-press then tracing down makes friction heavier, capped at 5");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx - 205, kCy - 20, 700);
  drag(e, t, now, kCx - 205, kCy - 20, kCx - 205, kCy + 130, 400);  // 150 px down
  EXPECT(e.frictionLevel() == 5);
  EXPECT(t.frictionChanges == 2);  // 3 -> 4 -> 5, then clamped
  release(e, t, now, 50);
  EXPECT(t.modeToggles == 0);
}

void testRimHoldReleasedWithoutTraceTogglesOnRelease() {
  std::puts("rim long-press released without tracing toggles mode at release");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx + 205, kCy, 700);
  EXPECT(t.modeToggles == 0);
  EXPECT(e.mode() == Mode::Trackpad);
  release(e, t, now, 50);
  EXPECT(t.modeToggles == 1);
  EXPECT(e.mode() == Mode::Trackball);
  EXPECT(e.frictionLevel() == 3);
}

void testRimHoldTraceAtLimitStillSuppressesToggle() {
  std::puts("tracing at the friction limit changes nothing and does not toggle mode");
  Engine e;
  e.setFrictionLevel(1);
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx + 205, kCy, 700);
  drag(e, t, now, kCx + 205, kCy, kCx + 205, kCy - 60, 300);
  release(e, t, now, 50);
  EXPECT(e.frictionLevel() == 1);
  EXPECT(t.frictionChanges == 0);
  EXPECT(t.modeToggles == 0);
}

void testRimHoldHorizontalTraceSuppressesToggle() {
  std::puts("any trace after a rim hold (even sideways) means adjust: no toggle, no scroll");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx, kCy - 205, 700);
  drag(e, t, now, kCx, kCy - 205, kCx + 40, kCy - 205, 200);
  release(e, t, now, 50);
  EXPECT(t.modeToggles == 0);
  EXPECT(e.frictionLevel() == 3);
  EXPECT(t.wheel == 0 && t.dx == 0 && t.dy == 0);
}

void testRimHoldNetZeroTraceKeepsLevel() {
  std::puts("tracing up then back down returns to the same level without toggling");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx + 205, kCy, 700);
  drag(e, t, now, kCx + 205, kCy, kCx + 205, kCy - 45, 200);
  EXPECT(e.frictionLevel() == 1);
  drag(e, t, now, kCx + 205, kCy - 45, kCx + 205, kCy, 200);
  release(e, t, now, 50);
  EXPECT(e.frictionLevel() == 3);
  EXPECT(t.modeToggles == 0);
}

void testRimHoldSurvivesShortDropout() {
  std::puts("a one-frame dropout during a rim hold keeps adjusting; a real lift toggles");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  hold(e, t, now, kCx + 205, kCy, 700);
  release(e, t, now, 0);  // one missing frame, shorter than releaseGraceMs
  EXPECT(e.adjustingFriction());
  EXPECT(t.modeToggles == 0);
  hold(e, t, now, kCx + 205, kCy, 50);
  release(e, t, now, 50);
  EXPECT(!e.adjustingFriction());
  EXPECT(t.modeToggles == 1);
}

void testCentreLongPressRejectsLargeWobble() {
  std::puts("a centre touch drifting 20 px is a move, not a voice long-press");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  wobble(e, t, now, kCx, kCy, 10, 700);  // 20 px span > 16 px slop
  EXPECT(t.voiceDown == 0);
  release(e, t, now, 50);
}

void testStartFrictionLevelIsClamped() {
  std::puts("an out-of-range startFrictionLevel is clamped");
  pointer::Config c;
  c.startFrictionLevel = 42;
  Engine e(c);
  EXPECT(e.frictionLevel() == 5);
}

// SPEC.md「画面」: the comet follows the finger while the rim scrolls.
void testRimScrollingReportsFingerAngle() {
  std::puts("rimScrolling() is true only while tracing the rim, with the finger's angle");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  EXPECT(!e.rimScrolling());
  const double r = 205.0;
  const double pi = std::acos(-1.0);
  // Start at 12 o'clock (-90 deg) and trace clockwise to 3 o'clock (0 deg).
  for (int deg = -90; deg <= 0; deg += 3) {
    const double a = deg * pi / 180.0;
    accumulate(t, e.update(true, kCx + static_cast<int>(std::lround(r * std::cos(a))),
                           kCy + static_cast<int>(std::lround(r * std::sin(a))), now));
    now += kTick;
  }
  EXPECT(e.rimScrolling());
  EXPECT(std::fabs(e.touchAngleDeg() - 0.0f) < 2.0f);
  release(e, t, now, 50);
  EXPECT(!e.rimScrolling());
}

void testRimScrollingIsFalseForOtherGestures() {
  std::puts("rimScrolling() stays false for a centre drag, a rim hold and before the slop");
  Engine e;
  Totals t;
  uint32_t now = 1000;
  drag(e, t, now, kCx - 40, kCy, kCx + 40, kCy, 200);
  EXPECT(!e.rimScrolling());
  release(e, t, now, 50);
  // A still finger on the rim has not started scrolling yet.
  hold(e, t, now, kCx + 210, kCy, 100);
  EXPECT(!e.rimScrolling());
  // Holding long turns it into a rim hold (mode / friction), not a scroll.
  hold(e, t, now, kCx + 210, kCy, 700);
  EXPECT(!e.rimScrolling());
  drag(e, t, now, kCx + 210, kCy, kCx + 210, kCy - 60, 200);
  EXPECT(!e.rimScrolling());
  release(e, t, now, 50);
  // A radial swipe from the rim is cursor motion, not a scroll.
  drag(e, t, now, kCx + 210, kCy, kCx + 100, kCy, 150);
  EXPECT(!e.rimScrolling());
  release(e, t, now, 50);
}

}  // namespace

int main() {
  testShortTapClicksOnce();
  testJitterWithinSlopStillClicks();
  testSlowTouchWithoutMoveIsNotAClick();
  testDragMovesCursorInSameDirection();
  testFasterDragTravelsFurther();
  testLargeJumpIsClampedAndCarried();
  testLongPressCentreHoldsVoiceKey();
  testLongPressRimTogglesMode();
  testRimCircleScrolls();
  testTrackballFlickGlidesAndStops();
  testTrackpadFlickDoesNotGlide();
  testPauseBeforeLiftDoesNotGlide();
  testTouchCatchesGlideWithoutClick();
  testReleaseResetsForNextGesture();
  testOneFrameDropoutDoesNotEndVoiceOrClick();
  testOneFrameDropoutDoesNotSplitDrag();
  testCarryDoesNotLeakIntoNextGesture();
  testStraightSwipeFromRimMovesCursor();
  testRimBoundary();
  testRimScrollAcrossSeam();
  testRimFingerWobbleDoesNotRockTheWheel();
  testRimScrollReversesAfterAClearTurnBack();
  testMillisWraparound();
  testStalledLoopDoesNotJumpGlide();
  testCentreLongPressToleratesFingerWobble();
  testFrictionLevelDefaultsAndClamps();
  testHeavierFrictionStopsGlideSooner();
  testRimHoldTraceUpMakesFrictionLighter();
  testRimHoldTraceDownMakesFrictionHeavierAndClamps();
  testRimHoldReleasedWithoutTraceTogglesOnRelease();
  testRimHoldTraceAtLimitStillSuppressesToggle();
  testRimHoldHorizontalTraceSuppressesToggle();
  testRimHoldNetZeroTraceKeepsLevel();
  testRimHoldSurvivesShortDropout();
  testCentreLongPressRejectsLargeWobble();
  testStartFrictionLevelIsClamped();
  testRimScrollingReportsFingerAngle();
  testRimScrollingIsFalseForOtherGestures();
  if (failures == 0) {
    std::puts("ALL PASS");
    return 0;
  }
  std::printf("%d FAILURE(S)\n", failures);
  return 1;
}
