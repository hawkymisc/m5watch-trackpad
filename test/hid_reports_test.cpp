// SPDX-License-Identifier: MIT
// Host-side spec tests for HidReports.h (SPEC.md「接続」).
// Build: c++ -std=c++17 -Wall -Wextra -Iinclude test/hid_reports_test.cpp -o /tmp/hrt && /tmp/hrt

#include "HidReports.h"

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

void testRoutePrefersUsb() {
  std::puts("USB mounted wins over BLE; BLE when USB is absent; none otherwise");
  EXPECT(hid::chooseRoute(true, true) == hid::Route::Usb);
  EXPECT(hid::chooseRoute(true, false) == hid::Route::Usb);
  EXPECT(hid::chooseRoute(false, true) == hid::Route::Ble);
  EXPECT(hid::chooseRoute(false, false) == hid::Route::None);
}

void testMouseReportLayout() {
  std::puts("mouse report = buttons, x, y, wheel, pan as two's complement");
  const auto r = hid::makeMouseReport(hid::kButtonLeft | hid::kButtonRight, -1, 127, -127, 3);
  EXPECT(r.bytes[0] == 0x03);
  EXPECT(r.bytes[1] == 0xFF);
  EXPECT(r.bytes[2] == 0x7F);
  EXPECT(r.bytes[3] == 0x81);
  EXPECT(r.bytes[4] == 0x03);
  EXPECT(hid::makeMouseReport(0xFF, 0, 0, 0, 0).bytes[0] == 0x1F);  // only 5 buttons
}

void testKeyboardReportLayout() {
  std::puts("keyboard report carries one key in the first key slot");
  const auto down = hid::makeKeyboardReport(hid::kUsageSpace);
  EXPECT(down.bytes[0] == 0 && down.bytes[1] == 0);
  EXPECT(down.bytes[2] == 0x2C);
  const auto up = hid::makeKeyboardReport(0);
  for (unsigned i = 0; i < hid::kKeyboardReportSize; ++i) EXPECT(up.bytes[i] == 0);
}

void testReportMapDeclaresBothIds() {
  std::puts("report map declares report IDs 1 (mouse) and 2 (keyboard)");
  int ids = 0;
  for (unsigned i = 0; i + 1 < sizeof(hid::kReportMap); ++i) {
    if (hid::kReportMap[i] == 0x85) {
      ++ids;
      EXPECT(hid::kReportMap[i + 1] == ids);
    }
  }
  EXPECT(ids == 2);
}

void testReportMapSizesMatchReports() {
  std::puts("report map bit totals per ID match the report structs");
  unsigned bits[3] = {0, 0, 0};
  unsigned id = 0, size = 0, count = 0;
  for (unsigned i = 0; i + 1 < sizeof(hid::kReportMap);) {
    const unsigned char item = hid::kReportMap[i];
    const unsigned len = item & 0x03;
    const unsigned value = len ? hid::kReportMap[i + 1] : 0;
    if (item == 0x85) id = value;
    if (item == 0x75) size = value;
    if (item == 0x95) count = value;
    if ((item & 0xFC) == 0x80 && id < 3) bits[id] += size * count;  // Input
    i += 1 + (len == 3 ? 4 : len);
  }
  EXPECT(bits[1] == hid::kMouseReportSize * 8);
  EXPECT(bits[2] == hid::kKeyboardReportSize * 8);
}

}  // namespace

int main() {
  testRoutePrefersUsb();
  testMouseReportLayout();
  testKeyboardReportLayout();
  testReportMapDeclaresBothIds();
  testReportMapSizesMatchReports();
  if (failures == 0) {
    std::puts("ALL PASS");
    return 0;
  }
  std::printf("%d FAILURE(S)\n", failures);
  return 1;
}
