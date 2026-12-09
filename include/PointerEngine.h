// SPDX-License-Identifier: MIT
// Turns single-point touch samples from the StopWatch's round panel into
// relative mouse motion, wheel notches, taps and long-press events.
// Pure C++ (no Arduino) so the behaviour is tested on the host: see
// test/pointer_engine_test.cpp and SPEC.md「操作」.
#pragma once

#include <cmath>
#include <cstdint>

namespace pointer {

constexpr int kFrictionLevels = 5;

enum class Mode : std::uint8_t { Trackpad, Trackball };

struct Config {
  int centerX = 233;
  int centerY = 233;
  int rimInnerRadius = 185;       // touches starting at or beyond this radius scroll
  std::uint32_t tapMaxMs = 220;   // a still touch up to this long is a click
  int slopPx = 16;                // movement below this is "still" (absorbs finger wobble)
  std::uint32_t longPressMs = 600;
  float gain = 1.0f;              // cursor px per finger px at low speed
  float accelPerPxPerMs = 1.2f;   // extra gain per (finger px/ms)
  float maxAccel = 4.0f;          // cap of the acceleration multiplier
  float scrollDegPerNotch = 5.0f;
  float flickMinPxPerMs = 0.35f;  // release speed needed to start a glide
  // Glide decay time constant per friction level 1 (light) .. 5 (heavy).
  float glideTimeConstantsMs[kFrictionLevels] = {900.0f, 500.0f, 280.0f, 160.0f, 90.0f};
  int startFrictionLevel = 3;
  int frictionStepPx = 20;  // vertical travel per level while adjusting (the ring
                            // leaves ~28 px above/below a finger at 12/6 o'clock)
  float glideStopPxPerMs = 0.02f;
  std::uint32_t velocityWindowMs = 80;  // history used to estimate release speed
  std::uint32_t staleMoveMs = 60;       // no movement this long before lift = no flick
  std::uint32_t releaseGraceMs = 30;    // a lift shorter than this is a dropped frame
  std::uint32_t maxGlideStepMs = 30;    // cap per-frame glide travel after a stall
  Mode startMode = Mode::Trackpad;
};

struct Output {
  std::int8_t dx = 0;
  std::int8_t dy = 0;
  std::int8_t wheel = 0;  // HID convention: positive = scroll up
  bool click = false;     // emit one left click (press + release)
  bool voiceDown = false; // press the voice key and keep it pressed
  bool voiceUp = false;   // release the voice key
  bool modeToggled = false;
  bool rimHold = false;          // rim long-press reached: release toggles, trace adjusts
  bool frictionChanged = false;  // friction level changed this frame
};

class Engine {
 public:
  Engine() : Engine(Config{}) {}
  explicit Engine(const Config& config) : cfg_(config), mode_(config.startMode) {
    setFrictionLevel(config.startFrictionLevel);
  }

  Output update(bool touching, int x, int y, std::uint32_t nowMs) {
    Output out;
    if (touching) {
      liftPending_ = false;  // a short dropout continues the same gesture
      if (!touching_) {
        beginTouch(x, y, nowMs);
      } else {
        continueTouch(x, y, nowMs, out);
      }
    } else if (touching_) {
      if (!liftPending_) {
        liftPending_ = true;
        liftMs_ = nowMs;
      } else if (nowMs - liftMs_ >= cfg_.releaseGraceMs) {
        liftPending_ = false;
        endTouch(liftMs_, out);
      }
    } else if (gliding_) {
      glide(nowMs);
    }
    lastUpdateMs_ = nowMs;
    drain(out);
    return out;
  }

  Mode mode() const { return mode_; }
  bool gliding() const { return gliding_; }
  bool voiceActive() const { return voiceActive_; }
  bool touching() const { return touching_; }
  bool adjustingFriction() const { return rimHold_; }
  // True while the finger is tracing the rim (scrolling), for the UI.
  bool rimScrolling() const {
    return touching_ && moved_ && !longPressFired_ && region_ == Region::Rim;
  }
  // Angle of the last touch around the panel centre, in degrees:
  // 0 = 3 o'clock, positive = clockwise on screen (y grows downward).
  float touchAngleDeg() const { return angle(lastX_, lastY_); }
  int frictionLevel() const { return frictionLevel_; }
  void setFrictionLevel(int level) {
    frictionLevel_ = level < kMinFriction ? kMinFriction : (level > kMaxFriction ? kMaxFriction : level);
  }

  static constexpr int kMinFriction = 1;
  static constexpr int kMaxFriction = kFrictionLevels;

 private:
  enum class Region : std::uint8_t { Centre, Rim };

  struct Sample {
    std::uint32_t t = 0;
    int x = 0;
    int y = 0;
  };
  static constexpr int kHistory = 16;

  void beginTouch(int x, int y, std::uint32_t now) {
    touching_ = true;
    caughtGlide_ = gliding_;
    gliding_ = false;
    glideVx_ = glideVy_ = 0.0f;
    startMs_ = now;
    startX_ = lastX_ = x;
    startY_ = lastY_ = y;
    moved_ = false;
    longPressFired_ = false;
    angleAccum_ = 0.0f;
    lastNotchDir_ = 0;
    // Leftover sub-pixel / clamped motion belongs to the previous gesture.
    accX_ = accY_ = 0.0f;
    accWheel_ = 0;
    const float r = radius(x, y);
    region_ = r >= static_cast<float>(cfg_.rimInnerRadius) ? Region::Rim : Region::Centre;
    lastAngle_ = angle(x, y);
    historyCount_ = 0;
    pushSample(now, x, y);
  }

  void continueTouch(int x, int y, std::uint32_t now, Output& out) {
    if (voiceActive_) {
      lastX_ = x;
      lastY_ = y;
      return;
    }
    if (rimHold_) {
      adjustFriction(x, y, out);
      return;
    }
    if (!moved_) {
      const int ddx = x - startX_;
      const int ddy = y - startY_;
      if (ddx * ddx + ddy * ddy >= cfg_.slopPx * cfg_.slopPx) {
        moved_ = true;
        // On the rim only a movement along the circle scrolls; a swipe toward
        // or away from the centre is ordinary cursor motion.
        if (region_ == Region::Rim && isRadial(ddx, ddy)) region_ = Region::Centre;
        // Emit the motion swallowed while inside the slop so a drag starts
        // where the finger started.
        lastX_ = startX_;
        lastY_ = startY_;
        lastAngle_ = angle(startX_, startY_);
      } else {
        if (!longPressFired_ && now - startMs_ >= cfg_.longPressMs) {
          longPressFired_ = true;
          if (region_ == Region::Centre) {
            voiceActive_ = true;
            out.voiceDown = true;
          } else {
            // Decide at release: tracing up/down first adjusts friction instead.
            rimHold_ = true;
            frictionAdjusted_ = false;
            frictionAnchorY_ = y;
            holdX_ = x;
            holdY_ = y;
            out.rimHold = true;
          }
        }
        return;
      }
    }
    if (longPressFired_) return;  // rim long-press already used this touch

    if (x != lastX_ || y != lastY_) pushSample(now, x, y);
    if (region_ == Region::Rim) {
      scrollTo(x, y);
    } else {
      const float dx = static_cast<float>(x - lastX_);
      const float dy = static_cast<float>(y - lastY_);
      const float k = cfg_.gain * accelFactor(speedPxPerMs(now));
      accX_ += dx * k;
      accY_ += dy * k;
    }
    lastX_ = x;
    lastY_ = y;
  }

  void endTouch(std::uint32_t now, Output& out) {
    touching_ = false;
    if (voiceActive_) {
      voiceActive_ = false;
      out.voiceUp = true;
      return;
    }
    if (rimHold_) {
      rimHold_ = false;
      if (!frictionAdjusted_) {
        mode_ = mode_ == Mode::Trackpad ? Mode::Trackball : Mode::Trackpad;
        out.modeToggled = true;
      }
      return;
    }
    if (!moved_) {
      if (!caughtGlide_ && !longPressFired_ && now - startMs_ <= cfg_.tapMaxMs) {
        out.click = true;
      }
      return;
    }
    if (region_ == Region::Centre && mode_ == Mode::Trackball) {
      float vx = 0.0f;
      float vy = 0.0f;
      releaseVelocity(now, vx, vy);
      const float speed = std::sqrt(vx * vx + vy * vy);
      if (speed >= cfg_.flickMinPxPerMs) {
        const float k = cfg_.gain * accelFactor(speed);
        glideVx_ = vx * k;
        glideVy_ = vy * k;
        gliding_ = true;
      }
    }
  }

  void glide(std::uint32_t now) {
    const float dt = static_cast<float>(now - lastUpdateMs_);
    if (dt <= 0.0f) return;
    // Velocity decays over the real elapsed time, but one frame never travels
    // more than maxGlideStepMs worth, so a stalled loop does not fling.
    const float decay = std::exp(-dt / cfg_.glideTimeConstantsMs[frictionLevel_ - 1]);
    glideVx_ *= decay;
    glideVy_ *= decay;
    if (std::sqrt(glideVx_ * glideVx_ + glideVy_ * glideVy_) < cfg_.glideStopPxPerMs) {
      gliding_ = false;
      glideVx_ = glideVy_ = 0.0f;
      return;
    }
    const float step = dt < static_cast<float>(cfg_.maxGlideStepMs)
                           ? dt
                           : static_cast<float>(cfg_.maxGlideStepMs);
    accX_ += glideVx_ * step;
    accY_ += glideVy_ * step;
  }

  // Up (screen y decreasing) = lighter, down = heavier; one level per step.
  void adjustFriction(int x, int y, Output& out) {
    // Any deliberate movement (beyond the slop) means "adjust", so release
    // never toggles the mode by surprise, even for a sideways trace.
    const int mx = x - holdX_;
    const int my = y - holdY_;
    if (mx * mx + my * my >= cfg_.slopPx * cfg_.slopPx) frictionAdjusted_ = true;
    const int step = cfg_.frictionStepPx;
    while (y - frictionAnchorY_ <= -step || y - frictionAnchorY_ >= step) {
      const int dir = y < frictionAnchorY_ ? -1 : 1;
      frictionAnchorY_ += dir * step;
      frictionAdjusted_ = true;  // a trace means "adjust", even at the limit
      const int before = frictionLevel_;
      setFrictionLevel(frictionLevel_ + dir);
      if (frictionLevel_ != before) out.frictionChanged = true;
    }
  }

  void scrollTo(int x, int y) {
    const float a = angle(x, y);
    float d = a - lastAngle_;
    while (d > 180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    lastAngle_ = a;
    // Screen y grows downward, so a positive angle delta is clockwise.
    // Clockwise scrolls down (negative HID wheel).
    angleAccum_ -= d;
    // Round to the nearest notch: the first notch arrives after half a step,
    // and integer touch coordinates cannot hit exact multiples anyway.
    const float q = angleAccum_ / cfg_.scrollDegPerNotch;
    int whole = static_cast<int>(std::lround(q));
    // Right after a notch the leftover sits near the opposite boundary, so a
    // resting finger's 1 px wobble would send +1/-1/+1. Turning back needs a
    // little more than half a notch.
    const bool reverses = lastNotchDir_ != 0 && whole != 0 && (whole > 0) != (lastNotchDir_ > 0);
    if (reverses && std::fabs(q) < 0.5f + kReverseHysteresis) whole = 0;
    if (whole != 0) {
      accWheel_ += whole;
      angleAccum_ -= static_cast<float>(whole) * cfg_.scrollDegPerNotch;
      lastNotchDir_ = whole > 0 ? 1 : -1;
    }
  }

  // Moves whole pixels / notches from the accumulators into the report,
  // clamped to one HID report; the remainder carries to the next frame.
  void drain(Output& out) {
    out.dx = takeInt8(accX_);
    out.dy = takeInt8(accY_);
    const int w = accWheel_ > 127 ? 127 : (accWheel_ < -127 ? -127 : accWheel_);
    accWheel_ -= w;
    out.wheel = static_cast<std::int8_t>(w);
  }

  static std::int8_t takeInt8(float& acc) {
    float whole = std::trunc(acc);
    if (whole > 127.0f) whole = 127.0f;
    if (whole < -127.0f) whole = -127.0f;
    acc -= whole;
    return static_cast<std::int8_t>(whole);
  }

  float accelFactor(float speedPxPerMs) const {
    float f = 1.0f + cfg_.accelPerPxPerMs * speedPxPerMs;
    if (f > cfg_.maxAccel) f = cfg_.maxAccel;
    if (f < 1.0f) f = 1.0f;
    return f;
  }

  void pushSample(std::uint32_t t, int x, int y) {
    Sample& s = history_[historyHead_];
    s.t = t;
    s.x = x;
    s.y = y;
    historyHead_ = (historyHead_ + 1) % kHistory;
    if (historyCount_ < kHistory) ++historyCount_;
  }

  const Sample& sampleAgo(int i) const {  // 0 = newest
    return history_[(historyHead_ - 1 - i + kHistory * 2) % kHistory];
  }

  // Finger velocity over the recent window, in px/ms.
  bool windowVelocity(std::uint32_t now, float& vx, float& vy) const {
    vx = vy = 0.0f;
    if (historyCount_ < 2) return false;
    const Sample& newest = sampleAgo(0);
    const Sample* oldest = &newest;
    for (int i = 1; i < historyCount_; ++i) {
      const Sample& s = sampleAgo(i);
      if (now - s.t > cfg_.velocityWindowMs) break;
      oldest = &s;
    }
    if (oldest == &newest) {
      oldest = &sampleAgo(1);  // window too short: use the previous move
    }
    const float dt = static_cast<float>(newest.t - oldest->t);
    if (dt <= 0.0f) return false;
    vx = static_cast<float>(newest.x - oldest->x) / dt;
    vy = static_cast<float>(newest.y - oldest->y) / dt;
    return true;
  }

  float speedPxPerMs(std::uint32_t now) const {
    float vx = 0.0f;
    float vy = 0.0f;
    if (!windowVelocity(now, vx, vy)) return 0.0f;
    return std::sqrt(vx * vx + vy * vy);
  }

  void releaseVelocity(std::uint32_t now, float& vx, float& vy) const {
    vx = vy = 0.0f;
    if (historyCount_ < 2) return;
    if (now - sampleAgo(0).t > cfg_.staleMoveMs) return;  // finger had stopped
    windowVelocity(now, vx, vy);
  }

  // True when (dx, dy) points more toward/away from the centre than along
  // the circle through the touch start.
  bool isRadial(int dx, int dy) const {
    const float rx = static_cast<float>(startX_ - cfg_.centerX);
    const float ry = static_cast<float>(startY_ - cfg_.centerY);
    const float radial = std::fabs(rx * dx + ry * dy);
    const float tangential = std::fabs(rx * dy - ry * dx);
    return radial > tangential;
  }

  float radius(int x, int y) const {
    const float dx = static_cast<float>(x - cfg_.centerX);
    const float dy = static_cast<float>(y - cfg_.centerY);
    return std::sqrt(dx * dx + dy * dy);
  }

  float angle(int x, int y) const {
    return std::atan2(static_cast<float>(y - cfg_.centerY),
                      static_cast<float>(x - cfg_.centerX)) *
           57.29578f;
  }

  Config cfg_;
  Mode mode_;
  bool touching_ = false;
  bool moved_ = false;
  bool longPressFired_ = false;
  bool voiceActive_ = false;
  bool caughtGlide_ = false;
  bool liftPending_ = false;
  bool rimHold_ = false;
  bool frictionAdjusted_ = false;
  int frictionAnchorY_ = 0;
  int holdX_ = 0;
  int holdY_ = 0;
  int frictionLevel_ = 3;
  std::uint32_t liftMs_ = 0;
  bool gliding_ = false;
  Region region_ = Region::Centre;
  std::uint32_t startMs_ = 0;
  std::uint32_t lastUpdateMs_ = 0;
  int startX_ = 0;
  int startY_ = 0;
  int lastX_ = 0;
  int lastY_ = 0;
  float lastAngle_ = 0.0f;
  float angleAccum_ = 0.0f;
  int lastNotchDir_ = 0;  // sign of the last wheel notch in this touch
  static constexpr float kReverseHysteresis = 0.2f;  // of a notch
  float accX_ = 0.0f;
  float accY_ = 0.0f;
  int accWheel_ = 0;
  float glideVx_ = 0.0f;
  float glideVy_ = 0.0f;
  Sample history_[kHistory];
  int historyHead_ = 0;
  int historyCount_ = 0;
};

}  // namespace pointer
