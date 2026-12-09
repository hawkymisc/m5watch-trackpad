// SPDX-License-Identifier: MIT
// BLE HID over GATT (Bluedroid, Arduino-ESP32 2.x) exposing the composite
// mouse + keyboard report map from HidReports.h.
// Security and PnP handling follow buddy-watch src/CodexMicroBle.cpp
// (https://github.com/hawkymisc/buddy-watch)
// (MIT, imliubo / digitsisyph): Just Works bonding, and PnP fields pre-swapped
// because BLEHIDDevice::pnp() serialises them big-endian.

#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <HIDTypes.h>
#include <Preferences.h>
#include <esp_gap_ble_api.h>

#include <atomic>

#include "Transports.h"

namespace ble_mouse {
namespace {

// Espressif's VID with a project-local PID (not an assigned identifier).
constexpr uint16_t kVendorId = 0x303A;
constexpr uint16_t kProductId = 0x8361;
constexpr uint16_t kAppearanceMouse = 0x03C2;

BLEHIDDevice* hidDevice = nullptr;
BLECharacteristic* mouseInput = nullptr;
BLECharacteristic* keyboardInput = nullptr;
std::atomic<int> connectionCount{0};

// Bonds written by a previous firmware on this chip (e.g. buddy-watch) make
// macOS pairing fail with ESP_AUTH_SMP_UNKNOWN_ERR (0x55, observed
// 2026-12-07). Clear them once per bond-schema revision.
constexpr uint8_t kBondSchema = 2;

int removeAllBonds() {
  const int count = esp_ble_get_bond_device_num();
  if (count <= 0) return 0;
  auto* devices = new esp_ble_bond_dev_t[count];
  int listed = count;
  int removed = 0;
  if (esp_ble_get_bond_device_list(&listed, devices) == ESP_OK) {
    for (int i = 0; i < listed; ++i) {
      if (esp_ble_remove_bond_device(devices[i].bd_addr) == ESP_OK) ++removed;
    }
  } else {
    Serial.println("BLE bond list read failed");
  }
  delete[] devices;
  return removed;
}

void clearForeignBondsOnce() {
  Preferences prefs;
  if (!prefs.begin("swmouse", false)) {
    Serial.println("BLE bond schema prefs open failed; bonds left as is");
    return;
  }
  if (prefs.getUChar("bond_rev", 0) != kBondSchema) {
    const int removed = removeAllBonds();
    prefs.putUChar("bond_rev", kBondSchema);
    Serial.printf("BLE cleared foreign bonds removed=%d\n", removed);
  }
  prefs.end();
}

uint16_t swapBytes(uint16_t value) {
  return static_cast<uint16_t>((value << 8) | (value >> 8));
}

class SecurityCallbacks final : public BLESecurityCallbacks {
 public:
  bool onSecurityRequest() override { return true; }
  uint32_t onPassKeyRequest() override { return 0; }
  void onPassKeyNotify(uint32_t) override {}
  bool onConfirmPIN(uint32_t) override { return true; }
  void onAuthenticationComplete(esp_ble_auth_cmpl_t result) override {
    Serial.printf("BLE pairing %s reason=0x%02X\n", result.success ? "complete" : "failed",
                  result.fail_reason);
    if (!result.success) {
      // Drop whatever half-state this peer left so the next attempt starts clean.
      const esp_err_t err = esp_ble_remove_bond_device(result.bd_addr);
      Serial.printf("BLE removed bond of failed peer err=0x%X\n", static_cast<unsigned>(err));
    }
  }
};

class ServerCallbacks final : public BLEServerCallbacks {
 public:
  void onConnect(BLEServer*) override {
    const int n = ++connectionCount;
    Serial.printf("BLE connected count=%d\n", n);
  }
  void onDisconnect(BLEServer*) override {
    int n = --connectionCount;
    if (n < 0) {
      connectionCount = 0;
      n = 0;
    }
    Serial.printf("BLE disconnected count=%d; advertising again\n", n);
    BLEDevice::startAdvertising();
  }
};

}  // namespace

void begin(const char* deviceName) {
  BLEDevice::init(deviceName);
  BLEDevice::setSecurityCallbacks(new SecurityCallbacks());
  clearForeignBondsOnce();
  auto* security = new BLESecurity();
  security->setCapability(ESP_IO_CAP_NONE);
  // Legacy Just Works bonding, as validated with macOS on this board by
  // buddy-watch. ESP_LE_AUTH_REQ_SC_BOND + setKeySize(16) failed
  // every macOS pairing with ESP_AUTH_SMP_UNKNOWN_ERR (0x55) on 2026-12-07.
  security->setAuthenticationMode(ESP_LE_AUTH_BOND);

  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  hidDevice = new BLEHIDDevice(server);
  hidDevice->manufacturer()->setValue("m5watch-trackpad");
  hidDevice->pnp(0x02, swapBytes(kVendorId), swapBytes(kProductId), swapBytes(0x0100));
  hidDevice->hidInfo(0x00, 0x01);
  hidDevice->reportMap(const_cast<uint8_t*>(hid::kReportMap), sizeof(hid::kReportMap));
  mouseInput = hidDevice->inputReport(hid::kMouseReportId);
  keyboardInput = hidDevice->inputReport(hid::kKeyboardReportId);
  hidDevice->startServices();
  hidDevice->setBatteryLevel(100);

  BLEAdvertising* advertising = BLEDevice::getAdvertising();
  advertising->setAppearance(kAppearanceMouse);
  advertising->addServiceUUID(hidDevice->hidService()->getUUID());
  advertising->setScanResponse(true);
  // Ask for a short connection interval (7.5-15 ms) for smooth motion.
  advertising->setMinPreferred(0x06);
  advertising->setMaxPreferred(0x0C);
  BLEDevice::startAdvertising();
  Serial.printf("BLE HID ready name=\"%s\" VID=%04X PID=%04X\n", deviceName, kVendorId,
                kProductId);
}

bool connected() { return connectionCount.load() > 0; }

bool sendMouse(const hid::MouseReport& report) {
  if (mouseInput == nullptr || !connected()) return false;
  mouseInput->setValue(const_cast<uint8_t*>(report.bytes), sizeof(report.bytes));
  mouseInput->notify();  // skips silently if the host has not subscribed yet
  return true;
}

bool sendKeyboard(const hid::KeyboardReport& report) {
  if (keyboardInput == nullptr || !connected()) return false;
  keyboardInput->setValue(const_cast<uint8_t*>(report.bytes), sizeof(report.bytes));
  keyboardInput->notify();
  return true;
}

void setBattery(uint8_t percent) {
  if (hidDevice == nullptr) return;
  hidDevice->setBatteryLevel(percent);
}

}  // namespace ble_mouse
