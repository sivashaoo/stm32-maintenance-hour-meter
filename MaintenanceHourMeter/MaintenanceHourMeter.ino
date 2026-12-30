// Preventive Maintenance Hour Meter | Sivasahoo
// NUCLEO-F410RB, 3.3 V passive switches and I2C FRAM.
#include <Arduino.h>
#include <Wire.h>

constexpr uint32_t RUN_PIN = D2;
constexpr uint32_t SERVICE_PIN = D3;
constexpr uint8_t FRAM = 0x50;
constexpr uint32_t CHECKPOINT_MS = 10000;
constexpr uint32_t HOLD_MS = 3000;
constexpr uint32_t DEBOUNCE_MS = 30;
constexpr uint64_t SERVICE_INTERVAL_MS = 8ULL * 60 * 60 * 1000; // 8 h demo
constexpr uint32_t MAGIC = 0x48524D31UL; // record version
constexpr uint8_t RECORD_SIZE = 28;
constexpr uint16_t SLOT_ADDR[2] = {0, 64};

struct Record {
  uint32_t sequence;
  uint64_t total;
  uint64_t servicedAt;
};

struct Input {
  uint32_t pin;
  bool raw = false;
  bool stable = false;
  uint32_t changedAt = 0;
  void begin(uint32_t p, uint32_t now) {
    pin = p;
    pinMode(pin, INPUT_PULLUP);
    raw = stable = digitalRead(pin) == LOW;
    changedAt = now;
  }
  bool update(uint32_t now) {
    bool pressed = digitalRead(pin) == LOW;
    if (pressed != raw) { raw = pressed; changedAt = now; }
    if (stable != raw && now - changedAt >= DEBOUNCE_MS) {
      stable = raw;
      return true;
    }
    return false;
  }
};

Input runInput, serviceInput;
Record current = {0, 0, 0};
int8_t activeSlot = -1;
bool initialized = false;
bool canCommission = false;
bool storageFault = false;
bool dirty = false;
bool serviceArmed = false;
bool serviceHeld = false;
uint32_t serviceStart = 0;
uint32_t lastTick = 0, lastAttempt = 0, lastPrint = 0;

void encodeLE(uint8_t* p, uint64_t value, uint8_t bytes) {
  for (uint8_t i = 0; i < bytes; ++i) {
    p[i] = uint8_t(value);
    value >>= 8;
  }
}

uint64_t decodeLE(const uint8_t* p, uint8_t bytes) {
  uint64_t value = 0;
  for (uint8_t i = 0; i < bytes; ++i) value |= uint64_t(p[i]) << (8 * i);
  return value;
}

uint32_t crc32(const uint8_t* p, uint8_t n) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (uint8_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (uint8_t b = 0; b < 8; ++b)
      crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320UL : 0);
  }
  return ~crc;
}

void packRecord(const Record& r, uint8_t* b) {
  encodeLE(b, MAGIC, 4);
  encodeLE(b + 4, r.sequence, 4);
  encodeLE(b + 8, r.total, 8);
  encodeLE(b + 16, r.servicedAt, 8);
  encodeLE(b + 24, crc32(b, 24), 4);
}

bool unpackRecord(const uint8_t* b, Record& r) {
  if (decodeLE(b, 4) != MAGIC || decodeLE(b + 24, 4) != crc32(b, 24)) return false;
  r.sequence = uint32_t(decodeLE(b + 4, 4));
  r.total = decodeLE(b + 8, 8);
  r.servicedAt = decodeLE(b + 16, 8);
  return r.servicedAt <= r.total;
}

bool readSlot(uint8_t slot, uint8_t* bytes) {
  uint16_t addr = SLOT_ADDR[slot];
  Wire.beginTransmission(FRAM);
  Wire.write(uint8_t(addr >> 8)); Wire.write(uint8_t(addr));
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(uint8_t(FRAM), uint8_t(RECORD_SIZE)) != RECORD_SIZE) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (uint8_t i = 0; i < RECORD_SIZE; ++i) bytes[i] = uint8_t(Wire.read());
  return true;
}

bool writeSlot(uint8_t slot, const uint8_t* bytes) {
  uint16_t addr = SLOT_ADDR[slot];
  Wire.beginTransmission(FRAM);
  Wire.write(uint8_t(addr >> 8)); Wire.write(uint8_t(addr));
  size_t n = Wire.write(bytes, RECORD_SIZE);
  uint8_t code = Wire.endTransmission();
  return n == RECORD_SIZE && code == 0;
}

// Alternate slots, retaining the previous valid checkpoint. A partial
// write is rejected by CRC; the new record is accepted only on readback.
bool checkpoint(uint64_t servicedAt) {
  lastAttempt = millis();
  Record candidate = {current.sequence + 1U, current.total, servicedAt};
  uint8_t target = activeSlot == 0 ? 1 : 0;
  uint8_t bytes[RECORD_SIZE], verify[RECORD_SIZE];
  packRecord(candidate, bytes);
  bool ok = writeSlot(target, bytes) && readSlot(target, verify);
  if (ok) {
    for (uint8_t i = 0; i < RECORD_SIZE; ++i)
      if (bytes[i] != verify[i]) { ok = false; break; }
  }
  if (!ok) {
    storageFault = true;
    Serial.println("FRAM checkpoint not verified; history may be incomplete.");
    return false;
  }
  current = candidate;
  activeSlot = target;
  storageFault = false;
  dirty = false;
  return true;
}

bool newer(uint32_t a, uint32_t b) {
  uint32_t delta = a - b;
  return delta != 0 && delta < 0x80000000UL;
}

void restoreHistory() {
  uint8_t bytes0[RECORD_SIZE], bytes1[RECORD_SIZE];
  if (!readSlot(0, bytes0) || !readSlot(1, bytes1)) {
    storageFault = true;
    Serial.println("FRAM unreadable. Inspect wiring and restart.");
    return;
  }
  Record a, b;
  bool va = unpackRecord(bytes0, a), vb = unpackRecord(bytes1, b);
  if (!va && !vb) {
    canCommission = true;
    Serial.println("No valid history. With run switch OFF, hold SERVICE for 3 s to initialize.");
    Serial.println("If this is an existing unit, recover history before initializing.");
    return;
  }
  bool pickB = vb && (!va || newer(b.sequence, a.sequence));
  current = pickB ? b : a;
  activeSlot = pickB ? 1 : 0;
  initialized = true;
  Serial.println("Restored valid runtime checkpoint.");
}

void printDuration(uint64_t ms) {
  // Print as hours:minutes:seconds, including beyond 24 hours.
  uint64_t sec = ms / 1000;
  uint64_t h = sec / 3600;
  char reversed[21];
  uint8_t len = 0;
  do { reversed[len++] = char('0' + h % 10); h /= 10; } while (h);
  while (len) Serial.print(reversed[--len]);
  uint8_t m = (sec / 60) % 60, s = sec % 60;
  Serial.print(':'); if (m < 10) Serial.print('0'); Serial.print(m);
  Serial.print(':'); if (s < 10) Serial.print('0'); Serial.print(s);
}

void printStatus() {
  if (!initialized) {
    Serial.println(storageFault ? "NOT READY: storage fault" : "NOT READY: commissioning required");
    return;
  }
  uint64_t since = current.total - current.servicedAt;
  Serial.print(runInput.stable ? "RUN " : "STOP ");
  Serial.print("Lifetime="); printDuration(current.total);
  Serial.print("  Since service="); printDuration(since);
  Serial.print("  Remaining=");
  printDuration(since >= SERVICE_INTERVAL_MS ? 0 : SERVICE_INTERVAL_MS - since);
  Serial.print(since >= SERVICE_INTERVAL_MS ? "  SERVICE DUE" : "  OK");
  if (storageFault) Serial.print("  [CHECKPOINT FAULT]");
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  Wire.setSDA(PB9); Wire.setSCL(PB8);
  Wire.begin(); Wire.setClock(100000);
  restoreHistory();
  uint32_t now = millis();
  runInput.begin(RUN_PIN, now);
  serviceInput.begin(SERVICE_PIN, now);
  lastTick = lastAttempt = lastPrint = now;
  printStatus();
}

void loop() {
  uint32_t now = millis();
  uint32_t elapsed = now - lastTick;
  lastTick = now;
  if (initialized && runInput.stable) {
    current.total += elapsed;
    dirty = true;
  }
  bool runChanged = runInput.update(now);
  serviceInput.update(now);
  // A released button must first be observed, and running cancels the hold.
  if (!serviceInput.stable) {
    serviceArmed = true;
    serviceHeld = false;
  } else if (runInput.raw || runInput.stable) {
    serviceArmed = serviceHeld = false;
  } else if (serviceArmed) {
    if (!serviceHeld) { serviceHeld = true; serviceStart = now; }
    if (now - serviceStart >= HOLD_MS) {
      serviceArmed = serviceHeld = false;
      if (!initialized && canCommission) {
        current = {0, 0, 0};
        if (checkpoint(0)) {
          initialized = true;
          canCommission = false;
          Serial.println("Commissioned new runtime history.");
        }
      } else if (initialized) {
        // Preserve lifetime; only move the service baseline on verified save.
        if (checkpoint(current.total)) Serial.println("Service acknowledged.");
      }
    }
  }
  if (initialized && (dirty || storageFault)) {
    // Save immediately when stopping, otherwise at the interval.
    if ((runChanged && !runInput.stable) ||
        uint32_t(millis() - lastAttempt) >= CHECKPOINT_MS) checkpoint(current.servicedAt);
  }
  bool due = initialized && current.total - current.servicedAt >= SERVICE_INTERVAL_MS;
  bool attention = !initialized || storageFault;
  digitalWrite(LED_BUILTIN, attention ? ((now / 250) % 2) : due);
  if (now - lastPrint >= 1000) {
    lastPrint = now;
    printStatus();
  }
}
