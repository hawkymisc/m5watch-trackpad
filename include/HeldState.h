// SPDX-License-Identifier: MIT
#pragma once
// Tracks a held HID state (mouse buttons, the voice key) as two values: what
// we want the host to see, and what the host last received. A send that fails
// leaves the change pending, so it is resent until it gets through instead of
// leaving a button or Space held on the host. Pure C++; tested on the host.

#include <cstdint>

namespace hid {

class HeldState {
 public:
  void want(uint8_t value) { wanted_ = value; }
  uint8_t wanted() const { return wanted_; }

  // True while the host may not have received wanted().
  bool pending() const { return !known_ || delivered_ != wanted_; }

  // Call only after a send of `value` succeeded.
  void markDelivered(uint8_t value) {
    delivered_ = value;
    known_ = true;
  }

  // The host's state is unknown (for example after switching transport).
  void forget() { known_ = false; }

  // True if the host may still hold something (unknown counts as held).
  bool mayBeHeldOnHost() const { return !known_ || delivered_ != 0; }

 private:
  uint8_t wanted_ = 0;
  uint8_t delivered_ = 0;
  bool known_ = true;
};

}  // namespace hid
