// SPDX-License-Identifier: MIT
// HID report layout shared by the BLE and USB transports, plus the rule that
// picks which transport receives the reports. Pure C++ (host-tested).
#pragma once

#include <cstddef>
#include <cstdint>

namespace hid {

constexpr std::uint8_t kMouseReportId = 1;
constexpr std::uint8_t kKeyboardReportId = 2;

constexpr std::uint8_t kButtonLeft = 0x01;
constexpr std::uint8_t kButtonRight = 0x02;
constexpr std::uint8_t kButtonMiddle = 0x04;

// HID usage of the key held while the screen is long-pressed. Claude Code's
// default push-to-talk key is Space (voice:pushToTalk, hold mode).
constexpr std::uint8_t kUsageSpace = 0x2C;

// Report ID 1: mouse  [buttons(5 bits)+pad][X][Y][wheel][AC pan], all int8.
// Report ID 2: keyboard [modifiers][reserved][6 key usages].
constexpr std::uint8_t kReportMap[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x02,        // Usage (Mouse)
    0xA1, 0x01,        // Collection (Application)
    0x85, kMouseReportId,
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x05, 0x09,        //     Usage Page (Button)
    0x19, 0x01,        //     Usage Minimum (1)
    0x29, 0x05,        //     Usage Maximum (5)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x95, 0x05,        //     Report Count (5)
    0x75, 0x01,        //     Report Size (1)
    0x81, 0x02,        //     Input (Data, Var, Abs)
    0x95, 0x01,        //     Report Count (1)
    0x75, 0x03,        //     Report Size (3)
    0x81, 0x01,        //     Input (Const) padding
    0x05, 0x01,        //     Usage Page (Generic Desktop)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x09, 0x38,        //     Usage (Wheel)
    0x15, 0x81,        //     Logical Minimum (-127)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x03,        //     Report Count (3)
    0x81, 0x06,        //     Input (Data, Var, Rel)
    0x05, 0x0C,        //     Usage Page (Consumer)
    0x0A, 0x38, 0x02,  //     Usage (AC Pan)
    0x15, 0x81,        //     Logical Minimum (-127)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x01,        //     Report Count (1)
    0x81, 0x06,        //     Input (Data, Var, Rel)
    0xC0,              //   End Collection
    0xC0,              // End Collection

    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, kKeyboardReportId,
    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0xE0,        //   Usage Minimum (Left Control)
    0x29, 0xE7,        //   Usage Maximum (Right GUI)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data, Var, Abs) modifiers
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x01,        //   Input (Const) reserved
    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x05, 0x07,        //   Usage Page (Keyboard/Keypad)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data, Array)
    0xC0,              // End Collection
};

constexpr std::size_t kMouseReportSize = 5;
constexpr std::size_t kKeyboardReportSize = 8;

struct MouseReport {
  std::uint8_t bytes[kMouseReportSize] = {};
};

inline MouseReport makeMouseReport(std::uint8_t buttons, std::int8_t dx, std::int8_t dy,
                                   std::int8_t wheel, std::int8_t pan) {
  MouseReport r;
  r.bytes[0] = static_cast<std::uint8_t>(buttons & 0x1F);
  r.bytes[1] = static_cast<std::uint8_t>(dx);
  r.bytes[2] = static_cast<std::uint8_t>(dy);
  r.bytes[3] = static_cast<std::uint8_t>(wheel);
  r.bytes[4] = static_cast<std::uint8_t>(pan);
  return r;
}

struct KeyboardReport {
  std::uint8_t bytes[kKeyboardReportSize] = {};
};

// One key (or none when usage == 0); no modifiers.
inline KeyboardReport makeKeyboardReport(std::uint8_t usage) {
  KeyboardReport r;
  r.bytes[2] = usage;
  return r;
}

enum class Route : std::uint8_t { None, Usb, Ble };

// SPEC.md「接続」: USB wins while the host has it mounted and awake, so the
// same Mac never receives every movement twice.
inline Route chooseRoute(bool usbMountedAndAwake, bool bleConnected) {
  if (usbMountedAndAwake) return Route::Usb;
  if (bleConnected) return Route::Ble;
  return Route::None;
}

}  // namespace hid
