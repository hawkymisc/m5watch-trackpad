// SPDX-License-Identifier: MIT
// BLE HID (always) and USB HID (env:usb only) senders for the shared reports.
#pragma once

#include <Arduino.h>

#include "HidReports.h"

namespace ble_mouse {

void begin(const char* deviceName);
bool connected();
bool sendMouse(const hid::MouseReport& report);     // false = not delivered
bool sendKeyboard(const hid::KeyboardReport& report);
void setBattery(uint8_t percent);

}  // namespace ble_mouse

namespace usb_mouse {

// No-ops returning false when built without STOPWATCH_MOUSE_USB.
void begin();
bool ready();  // mounted by a host and not suspended
bool sendMouse(const hid::MouseReport& report);     // false = not delivered
bool sendKeyboard(const hid::KeyboardReport& report);

}  // namespace usb_mouse
