// SPDX-License-Identifier: MIT
// TinyUSB composite (CDC + HID) for env:usb. The HID interface uses the same
// report map as BLE, so the Mac sees one mouse + keyboard with report IDs 1/2.
//
// With ARDUINO_USB_CDC_ON_BOOT=1 the core calls USB.begin() in app_main(),
// before setup(). TinyUSB interfaces must be registered before that, so the
// HID device is a global object (constructed during static init) and the USB
// strings come from -DUSB_PRODUCT / -DUSB_MANUFACTURER in platformio.ini.

#include "Transports.h"

#if defined(STOPWATCH_MOUSE_USB)

#include <USB.h>
#include <USBHID.h>
#include <tusb.h>

namespace usb_mouse {
namespace {

class CompositeHid final : public USBHIDDevice {
 public:
  CompositeHid() { added_ = hid_.addDevice(this, sizeof(hid::kReportMap)); }
  bool added() const { return added_; }
  void begin() { hid_.begin(); }
  uint16_t _onGetDescriptor(uint8_t* buffer) override {
    memcpy(buffer, hid::kReportMap, sizeof(hid::kReportMap));
    return sizeof(hid::kReportMap);
  }
  bool send(uint8_t reportId, const uint8_t* data, size_t length) {
    return hid_.SendReport(reportId, data, length);
  }

 private:
  USBHID hid_;
  bool added_ = false;
};

CompositeHid composite;  // must exist before app_main() starts TinyUSB

bool sendReport(uint8_t reportId, const uint8_t* data, size_t length) {
  if (!ready()) return false;
  if (!composite.send(reportId, data, length)) {
    Serial.printf("USB report id=%u not sent (endpoint busy or host gone)\n", reportId);
    return false;
  }
  return true;
}

}  // namespace

void begin() {
  if (!composite.added()) {
    Serial.println("USB HID interface was not registered; BLE only");
    return;
  }
  composite.begin();
  Serial.println("USB HID interface registered");
}

// "Host has us mounted and awake". Endpoint-busy is handled per report, so a
// busy frame never flips the route to BLE (SPEC.md「接続」).
bool ready() { return composite.added() && tud_mounted() && !tud_suspended(); }

bool sendMouse(const hid::MouseReport& report) {
  return sendReport(hid::kMouseReportId, report.bytes, sizeof(report.bytes));
}

bool sendKeyboard(const hid::KeyboardReport& report) {
  return sendReport(hid::kKeyboardReportId, report.bytes, sizeof(report.bytes));
}

}  // namespace usb_mouse

#else  // BLE-only build: USB stays the ROM USB-Serial/JTAG console.

namespace usb_mouse {
void begin() {}
bool ready() { return false; }
bool sendMouse(const hid::MouseReport&) { return false; }
bool sendKeyboard(const hid::KeyboardReport&) { return false; }
}  // namespace usb_mouse

#endif
