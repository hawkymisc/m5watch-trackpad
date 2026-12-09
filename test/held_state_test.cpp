// SPDX-License-Identifier: MIT
// Host-side spec tests for HeldState.h (SPEC.md「接続」: a press or release the
// host did not receive is resent until it gets through, so nothing stays held).
// Build: c++ -std=c++17 -Wall -Wextra -Iinclude test/held_state_test.cpp -o /tmp/hst && /tmp/hst

#include "HeldState.h"

#include <cstdio>

namespace {

int failures = 0;

#define EXPECT(cond)                                                \
  do {                                                              \
    if (!(cond)) {                                                  \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                   \
    }                                                               \
  } while (0)

void testStartsReleasedAndSettled() {
  std::puts("a fresh state is released and has nothing to send");
  hid::HeldState s;
  EXPECT(s.wanted() == 0);
  EXPECT(!s.pending());
}

void testChangeIsPendingUntilDelivered() {
  std::puts("a wanted change stays pending until a send of it succeeds");
  hid::HeldState s;
  s.want(1);
  EXPECT(s.pending());
  s.markDelivered(1);
  EXPECT(!s.pending());
}

void testFailedReleaseIsRetried() {
  std::puts("a release whose send failed is still pending on the next frame");
  hid::HeldState s;
  s.want(1);
  s.markDelivered(1);
  s.want(0);  // the send of 0 failed, so nothing is marked delivered
  EXPECT(s.pending());
  s.want(0);  // next frame: the user is still not pressing
  EXPECT(s.pending());
  EXPECT(s.wanted() == 0);
}

void testPressThenFailedReleaseKeepsPressAsDelivered() {
  std::puts("a tap whose press got through but release failed leaves the release pending");
  hid::HeldState s;
  s.want(0);
  s.markDelivered(1);  // press of the tap delivered, release lost
  EXPECT(s.pending());
  EXPECT(s.wanted() == 0);
}

void testForgetMakesStatePending() {
  std::puts("after a route change the host state is unknown, so the wanted state is resent");
  hid::HeldState s;
  s.want(0);
  s.markDelivered(0);
  s.forget();
  EXPECT(s.pending());
  EXPECT(s.wanted() == 0);
  s.markDelivered(0);
  EXPECT(!s.pending());
}

void testDeliveredReportsLastAcknowledged() {
  std::puts("mayBeHeldOnHost reflects the last state the host received, unknown counts as held");
  hid::HeldState s;
  EXPECT(!s.mayBeHeldOnHost());
  s.want(3);
  EXPECT(!s.mayBeHeldOnHost());
  s.markDelivered(3);
  EXPECT(s.mayBeHeldOnHost());
  s.forget();
  EXPECT(s.mayBeHeldOnHost());
}

}  // namespace

int main() {
  testStartsReleasedAndSettled();
  testChangeIsPendingUntilDelivered();
  testFailedReleaseIsRetried();
  testPressThenFailedReleaseKeepsPressAsDelivered();
  testForgetMakesStatePending();
  testDeliveredReportsLastAcknowledged();
  if (failures != 0) {
    std::printf("%d FAILURE(S)\n", failures);
    return 1;
  }
  std::puts("ALL PASS");
  return 0;
}
