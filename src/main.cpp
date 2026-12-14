#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>

#include "secrets.h"  // generated from .env by scripts/load_env.py

constexpr uint8_t BUTTON_PIN = 9;  // BOOT button, pressed = LOW
constexpr uint8_t LED_PIN = 8;   // blue LED, lit = LOW
constexpr uint32_t DEBOUNCE_MS = 30;
// A link that is still unencrypted after this time is dropped
constexpr uint32_t PAIRING_TIMEOUT_MS = 30000;
constexpr uint32_t KEY_DELAY_MS = 15;
// Random pause between characters, ms
constexpr uint32_t PAUSE_MIN_MS = 50;
constexpr uint32_t PAUSE_MAX_MS = 100;
constexpr uint8_t REPORT_ID = 1;
constexpr uint8_t SHIFT = 0x02;  // left Shift in the modifier byte

// Standard keyboard descriptor: modifiers, reserved byte, 6 keys
static const uint8_t REPORT_MAP[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, REPORT_ID,   //   Report ID
    0x05, 0x07,        //   Usage Page (Key Codes)
    0x19, 0xE0,        //   Usage Minimum (Left Ctrl)
    0x29, 0xE7,        //   Usage Maximum (Right GUI)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data, Variable, Absolute)
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x01,        //   Input (Constant)
    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data, Array)
    0xC0               // End Collection
};

static NimBLECharacteristic *input = nullptr;
// Written by the BLE host task, read by loop()
static volatile uint16_t connHandle = BLE_HS_CONN_HANDLE_NONE;
static volatile uint32_t connectedAt = 0;
static volatile bool encrypted = false;
static volatile bool subscribed = false;  // host enabled input report notifications

static bool isReady() { return encrypted && subscribed; }

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *, NimBLEConnInfo &info) override {
    Serial.println("Connecting");
    connectedAt = millis();
    connHandle = info.getConnHandle();
    NimBLEDevice::startSecurity(info.getConnHandle());
  }

  void onAuthenticationComplete(NimBLEConnInfo &info) override {
    encrypted = info.isEncrypted();
    if (!encrypted) {
      Serial.println("Pairing failed");
      NimBLEDevice::getServer()->disconnect(info.getConnHandle());
    }
  }

  void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int reason) override {
    connHandle = BLE_HS_CONN_HANDLE_NONE;
    encrypted = false;
    subscribed = false;
    Serial.printf("Disconnected, reason %d\n", reason);
  }
} serverCallbacks;

class InputCallbacks : public NimBLECharacteristicCallbacks {
  // Also fires when a bonded host reconnects and its subscription is restored
  void onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &info, uint16_t subValue) override {
    // The stack may report this before onConnect(), so store the handle here too
    connHandle = info.getConnHandle();
    subscribed = subValue & 1;  // bit 0 = notifications
  }
} inputCallbacks;

// ASCII -> (modifier, HID code) for the US layout
static bool toKey(char c, uint8_t &mod, uint8_t &code) {
  mod = 0;
  if (c >= 'a' && c <= 'z') { code = 0x04 + (c - 'a'); return true; }
  if (c >= 'A' && c <= 'Z') { code = 0x04 + (c - 'A'); mod = SHIFT; return true; }
  if (c >= '1' && c <= '9') { code = 0x1E + (c - '1'); return true; }

  switch (c) {
    case '0':  code = 0x27; return true;
    case '\n': code = 0x28; return true;
    case '\t': code = 0x2B; return true;
    case ' ':  code = 0x2C; return true;
  }

  // Unshifted / shifted pairs that share a key
  static const struct { char plain, shifted; uint8_t code; } PAIRS[] = {
      {'-', '_', 0x2D}, {'=', '+', 0x2E}, {'[', '{', 0x2F}, {']', '}', 0x30},
      {'\\', '|', 0x31}, {';', ':', 0x33}, {'\'', '"', 0x34}, {'`', '~', 0x35},
      {',', '<', 0x36}, {'.', '>', 0x37}, {'/', '?', 0x38},
  };
  for (const auto &p : PAIRS) {
    if (c == p.plain) { code = p.code; return true; }
    if (c == p.shifted) { code = p.code; mod = SHIFT; return true; }
  }

  static const char DIGIT_SYMBOLS[] = "!@#$%^&*()";
  if (const char *found = strchr(DIGIT_SYMBOLS, c); c && found) {
    code = 0x1E + (found - DIGIT_SYMBOLS);
    mod = SHIFT;
    return true;
  }
  return false;
}

static void setLed(bool on) { digitalWrite(LED_PIN, on ? LOW : HIGH); }

static bool sendReport(uint8_t mod, uint8_t code) {
  const uint8_t report[8] = {mod, 0, code, 0, 0, 0, 0, 0};
  // The BLE queue may be full, give it time to drain
  for (int attempt = 0; attempt < 20 && isReady(); attempt++) {
    // This overload copies the report and returns the send error
    if (input->notify(report, sizeof(report), connHandle)) {
      delay(KEY_DELAY_MS);
      return true;
    }
    delay(KEY_DELAY_MS);
  }
  return false;
}

static void typeString(const char *text) {
  for (; *text; text++) {
    uint8_t mod, code;
    if (!toKey(*text, mod, code)) continue;
    setLed(true);  // blink on every key
    bool ok = sendReport(mod, code);
    ok = sendReport(0, 0) && ok;  // always release so the key does not stick
    setLed(false);
    if (!ok) {
      Serial.println("Typing aborted");
      return;
    }
    delay(random(PAUSE_MIN_MS, PAUSE_MAX_MS + 1));
  }
}

static void startKeyboard() {
  NimBLEDevice::init(DEVICE_NAME);
  NimBLEDevice::setPower(0);  // 0 dBm: enough for desk range, less heat
  NimBLEDevice::setSecurityAuth(true, false, true);  // bonding, no PIN, LE SC
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);

  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCallbacks, false);
  server->advertiseOnDisconnect(true);

  NimBLEHIDDevice *hid = new NimBLEHIDDevice(server);
  hid->setReportMap(const_cast<uint8_t *>(REPORT_MAP), sizeof(REPORT_MAP));
  hid->setManufacturer("Espressif");
  hid->setPnp(0x02, BLE_VID, BLE_PID, 0x0100);  // VID/PID are set in .env
  hid->setHidInfo(0x00, 0x01);
  hid->setBatteryLevel(100);
  input = hid->getInputReport(REPORT_ID);
  input->setCallbacks(&inputCallbacks);
  server->start();

  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->setAppearance(HID_KEYBOARD);
  adv->addServiceUUID(hid->getHidService()->getUUID());
  adv->enableScanResponse(true);
  adv->setName(DEVICE_NAME);
  adv->start();
}

static void dropUnpairedLink() {
  const uint16_t handle = connHandle;
  if (handle == BLE_HS_CONN_HANDLE_NONE || encrypted) return;
  if (millis() - connectedAt < PAIRING_TIMEOUT_MS) return;

  Serial.println("Pairing timed out");
  NimBLEDevice::getServer()->disconnect(handle);
  connectedAt = millis();  // do not repeat on every loop iteration
}

// returns true once per press
static bool buttonPressed() {
  static bool stable = HIGH, last = HIGH;
  static uint32_t changedAt = 0;

  bool now = digitalRead(BUTTON_PIN);
  if (now != last) {
    last = now;
    changedAt = millis();
  }
  if (now != stable && millis() - changedAt >= DEBOUNCE_MS) {
    stable = now;
    return stable == LOW;
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);
  setLed(true);  // lit while there is no connection
  startKeyboard();
}

void loop() {
  static bool wasReady = false;
  const bool ready = isReady();
  if (ready && !wasReady) Serial.println("Ready to type");
  wasReady = ready;

  dropUnpairedLink();
  setLed(!ready);
  if (buttonPressed()) {
    if (ready) {
      typeString(TYPE_STRING);
    } else {
      Serial.println("Not connected");
    }
  }
  delay(5);
}
