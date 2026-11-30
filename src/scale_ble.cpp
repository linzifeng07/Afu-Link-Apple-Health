#include "scale_ble.h"

#include <Arduino.h>
#include <BLEDevice.h>
#include <Preferences.h>

#include <atomic>
#include <ctime>

#include "history.h"
#include "ha_http.h"
#include "b1_receiver.h"

namespace scale {
namespace {
const BLEUUID kService(static_cast<uint16_t>(0xffb0));
const BLEUUID kWrite(static_cast<uint16_t>(0xffb1));
const BLEUUID kNotify(static_cast<uint16_t>(0xffb2));
constexpr uint8_t kRunningLed = LED_BUILTIN;         // D4, GPIO12, active high.
constexpr uint8_t kConnectionLed = LED_BUILTIN_AUX;  // D5, GPIO13, active high.
constexpr uint32_t kIdleDisconnectMs = 25000;
constexpr uint32_t kInitialHistoryWindowMs = 500;
constexpr size_t kHistoryQueueLength = 256;  // A D8 batch can report 255 remaining records.

enum class State { Starting, Scanning, Connecting, Receiving, Error };
std::atomic<State> state{State::Starting};
std::atomic<uint32_t> storedProfile{0};
std::atomic<uint32_t> scanCycles{0}, scanFailures{0}, advertisementsSeen{0};
std::atomic<uint32_t> namedMatches{0}, protocolMatches{0}, candidatesSeen{0};
std::atomic<uint32_t> connectionAttempts{0}, connectionSuccesses{0}, subscriptions{0}, notifications{0};
std::atomic<const char *> lastIssue{"none"};
QueueHandle_t frames = nullptr;
QueueHandle_t historyFrames = nullptr;
std::atomic<bool> historyOverflow{false};
std::atomic<unsigned> historyRejected{0};

void setState(State next) {
  const bool connected = next == State::Receiving;
  const bool wasConnected = state.exchange(next) == State::Receiving;
  if (connected != wasConnected) {
    digitalWrite(kConnectionLed, connected ? HIGH : LOW);
    Serial.printf("Scale: D5=%d\n", digitalRead(kConnectionLed));
  }
}

uint32_t pack(const Profile &profile) {
  return uint32_t(profile.age) | (uint32_t(profile.heightCm) << 8) | (uint32_t(profile.sex) << 16);
}

class Finder : public BLEAdvertisedDeviceCallbacks {
 public:
  void onResult(BLEAdvertisedDevice device) override {
    ++advertisementsSeen;
    const bool isB1 = device.getName().startsWith("AFU-BH-TZ-B1");
    const bool named = isB1 || device.getName().startsWith("AFU-WL");
    if (named) ++namedMatches;

    if (isB1) {
      if (device.isAdvertisingService(BLEUUID(static_cast<uint16_t>(0xfc50)))) ++protocolMatches;
      if (!device.isConnectable() || device.getRSSI() <= rssi) return;
      ++candidatesSeen;
      address = device.getAddress(); rssi = device.getRSSI(); b1 = true;
      return;
    }

    const String manufacturer = device.getManufacturerData();
    const bool wellandManufacturer = manufacturer.length() >= 2 && uint8_t(manufacturer[0]) == 0xac;
    bool match = wellandManufacturer && uint8_t(manufacturer[1]) == 0x27;
    for (int i = 0; !match && i < device.getServiceDataUUIDCount(); ++i) {
      match = device.getServiceDataUUID(i) == BLEUUID(static_cast<uint16_t>(0x27ac));
    }
    if (!match && !device.isAdvertisingService(kService)) return;
    ++protocolMatches;
    if (wellandManufacturer && uint8_t(manufacturer[1]) != 0x27) return;
    if (!device.isConnectable() || !named || device.getRSSI() <= rssi) return;
    ++candidatesSeen;

    address = device.getAddress();
    rssi = device.getRSSI();
    b1 = false;
  }

  BLEAddress address;
  int rssi = -128;
  bool b1 = false;
};

void onFrame(BLERemoteCharacteristic *, uint8_t *data, size_t size, bool) {
  ++notifications;
  const Frame frame = decode(data, size);
  if (frame.type == FrameType::History) {
    if (xQueueSend(historyFrames, &frame, 0) != pdPASS) historyOverflow = true;
    return;
  }
  if (frame.type == FrameType::None && size == kPacketSize && data[0] == 0xac && data[18] == 0xd8) {
    ++historyRejected;
  }
  if (frame.type != FrameType::None && xQueueSend(frames, &frame, 0) != pdPASS) {
    // Preserve room for the most recent result if a burst fills the queue.
    Frame oldest;
    xQueueReceive(frames, &oldest, 0);
    xQueueSend(frames, &frame, 0);
  }
}

uint32_t now() {
  const time_t value = time(nullptr);
  return value >= kClockReady ? static_cast<uint32_t>(value) : 0;
}

void store(Capture &capture, bool disconnected = false) {
  Record record;
  Profile profile;
  if (capture.take(record, profile, millis(), disconnected)) {
    if (!record.time) record.time = now();
    const auto result = history::append(record, profile);
    if (result == history::AppendResult::Duplicate) return;
    Serial.println(result == history::AppendResult::Saved ? "Scale: measurement saved" : "Scale: storage write failed");
    if (!ha_http::enqueueMeasurement(record, profile)) {
      Serial.println("HA: measurement queued unsuccessfully");
    }
  }
}

history::AppendResult importHistory(const Frame &frame, const Profile &profile) {
  Record record;
  record.source = RecordSource::ScaleHistory;
  record.time = frame.time;
  record.grams = frame.grams;
  record.centiKg = frame.centiKg;
  record.algorithm = frame.algorithm;
  record.adcCount = frame.adcCount;
  record.heightCm = profile.valid() ? profile.heightCm : 0;
  for (size_t i = 0; i < frame.adcCount; ++i) record.adc[i] = frame.adc[i];
  return history::append(record, profile);
}

void readSession(BLEClient &client, Capture &capture) {
  xQueueReset(frames);
  xQueueReset(historyFrames);
  historyOverflow = false;
  historyRejected = 0;
  client.getServices();
  auto *service = client.getService(kService);
  if (!service) service = client.getService(BLEUUID(kService).to128());
  if (!service) { lastIssue = "service_missing"; return; }
  auto *notify = service->getCharacteristic(kNotify);
  if (!notify) notify = service->getCharacteristic(BLEUUID(kNotify).to128());
  if (!notify || !notify->canNotify()) { lastIssue = "notify_missing"; return; }
  if (!notify->subscribe(true, onFrame)) { lastIssue = "subscribe_failed"; return; }
  ++subscriptions;
  lastIssue = "none";
  setState(State::Receiving);
  Serial.println("Scale: subscribed to FFB2");

  auto *writer = service->getCharacteristic(kWrite);
  if (!writer) writer = service->getCharacteristic(BLEUUID(kWrite).to128());
  uint32_t sentProfile = 0;
  const uint32_t subscribedAt = millis();
  uint32_t lastFrame = subscribedAt;
  unsigned historyReceived = 0;
  unsigned historySaved = 0;
  unsigned historyFailed = 0;
  const auto saveHistoryFrame = [&](const Frame &frame, const Profile &profile) {
    ++historyReceived;
    const auto result = importHistory(frame, profile);
    if (result == history::AppendResult::Saved) ++historySaved;
    if (result == history::AppendResult::Failed) ++historyFailed;
  };
  do {
    const Profile profile = getProfile();
    const uint32_t profileValue = pack(profile);
    const uint32_t clock = now();
    if (writer && profile.valid() && clock && profileValue != sentProfile) {
      uint8_t packet[kPacketSize];
      encodeProfile(packet, clock, profile);
      sentProfile = profileValue;
      if (!writer->writeValue(packet, sizeof(packet), !writer->canWriteNoResponse())) {
        Serial.println("Scale: could not send profile");
      }
    }
    Frame frame;
    const bool startingHistory = millis() - subscribedAt < kInitialHistoryWindowMs;
    // D8 replay arrives over FFB2 after subscribing/initializing. Drain queued history before live frames.
    if (xQueueReceive(historyFrames, &frame, startingHistory ? pdMS_TO_TICKS(40) : 0) == pdPASS) {
      lastFrame = millis();
      saveHistoryFrame(frame, profile);
      continue;
    }
    if (startingHistory) continue;
    if (xQueueReceive(frames, &frame, pdMS_TO_TICKS(40)) == pdPASS) {
      lastFrame = millis();
      capture.feed(frame, lastFrame, clock, profile);
    }
    store(capture);
  } while (client.isConnected() && millis() - lastFrame < kIdleDisconnectMs);

  if (!client.isConnected()) setState(State::Scanning);
  Frame remaining;
  const Profile profile = getProfile();
  while (xQueueReceive(historyFrames, &remaining, 0) == pdPASS) saveHistoryFrame(remaining, profile);
  while (xQueueReceive(frames, &remaining, 0) == pdPASS) {
    capture.feed(remaining, millis(), now(), profile);
    store(capture);
  }
  store(capture, true);
  if (historyReceived || historyRejected.load() || historyOverflow.load()) {
    Serial.printf("Scale: D8 received=%u saved=%u failed=%u rejected=%u overflow=%u\n",
                  historyReceived, historySaved, historyFailed, historyRejected.load(), unsigned(historyOverflow.load()));
  }
}

void receiver(void *) {
  if (!BLEDevice::init("")) {
    lastIssue = "bluetooth_init_failed";
    setState(State::Error);
    vTaskDelete(nullptr);
    return;
  }
  auto *client = BLEDevice::createClient();
  if (!client) {
    setState(State::Error);
    vTaskDelete(nullptr);
    return;
  }
  auto *scan = BLEDevice::getScan();
  Finder finder;
  scan->setAdvertisedDeviceCallbacks(&finder);
  scan->setActiveScan(true);
  scan->setInterval(150);
  scan->setWindow(70);
  scan->setDuplicateFilter(true);
  Capture capture;
  BLEAddress activeScale;
  for (;;) {
    setState(State::Scanning);
    finder.rssi = -128;
    if (!scan->start(2, false)) ++scanFailures;
    ++scanCycles;
    scan->clearResults();
    if (finder.rssi != -128) {
      setState(State::Connecting);
      ++connectionAttempts;
      if (client->connect(finder.address)) {
        ++connectionSuccesses;
        if (finder.address != activeScale) {
          activeScale = finder.address;
          capture = {};
        }
        if (finder.b1) {
          const bool okay = b1::receive(*client, [] { ++subscriptions; setState(State::Receiving); });
          lastIssue = okay ? "none" : "b1_session_failed";
        } else {
          readSession(*client, capture);
        }
        if (client->isConnected()) client->disconnect();
      } else {
        lastIssue = "connect_failed";
      }
      setState(State::Scanning);
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
}  // namespace

Profile getProfile() {
  const uint32_t stored = storedProfile.load();
  return {uint8_t(stored), uint8_t(stored >> 8), uint8_t(stored >> 16)};
}

bool saveProfile(const Profile &profile) {
  if (!profile.valid()) return false;
  const uint32_t value = pack(profile);
  if (value == storedProfile.load()) return true;
  Preferences prefs;
  if (!prefs.begin("scale")) return false;
  const size_t written = prefs.putUInt("profile", value);
  if (written != sizeof(value)) return false;
  storedProfile = value;
  return true;
}

bool beginReceiver() {
  pinMode(kRunningLed, OUTPUT);
  pinMode(kConnectionLed, OUTPUT);
  digitalWrite(kConnectionLed, LOW);
  digitalWrite(kRunningLed, HIGH);
  Serial.printf("Scale: LuatOS LEDs D4=%d D5=%d\n", digitalRead(kRunningLed), digitalRead(kConnectionLed));

  Preferences prefs;
  if (prefs.begin("scale", true)) {
    storedProfile = prefs.getUInt("profile", 0);
    prefs.end();
  }
  frames = xQueueCreate(32, sizeof(Frame));
  historyFrames = xQueueCreate(kHistoryQueueLength, sizeof(Frame));
  if (frames && historyFrames && xTaskCreate(receiver, "scale-rx", 6144, nullptr, 1, nullptr) == pdPASS) return true;
  if (frames) vQueueDelete(frames);
  if (historyFrames) vQueueDelete(historyFrames);
  setState(State::Error);
  return false;
}

const char *receiverStatus() {
  switch (state.load()) {
    case State::Starting: return "starting";
    case State::Scanning: return "scanning";
    case State::Connecting: return "connecting";
    case State::Receiving: return "receiving";
    case State::Error: return "error";
  }
  return "error";
}

String receiverDiagnostics() {
  char json[600];
  snprintf(json, sizeof(json),
      "{\"state\":\"%s\",\"uptimeSeconds\":%lu,\"scanCycles\":%lu,\"scanFailures\":%lu,"
      "\"advertisements\":%lu,\"nameMatches\":%lu,\"protocolMatches\":%lu,\"candidates\":%lu,"
      "\"connectionAttempts\":%lu,\"connectionSuccesses\":%lu,\"subscriptions\":%lu,"
      "\"notifications\":%lu,\"lastIssue\":\"%s\"}",
      receiverStatus(), static_cast<unsigned long>(millis() / 1000),
      static_cast<unsigned long>(scanCycles.load()), static_cast<unsigned long>(scanFailures.load()),
      static_cast<unsigned long>(advertisementsSeen.load()), static_cast<unsigned long>(namedMatches.load()),
      static_cast<unsigned long>(protocolMatches.load()), static_cast<unsigned long>(candidatesSeen.load()),
      static_cast<unsigned long>(connectionAttempts.load()), static_cast<unsigned long>(connectionSuccesses.load()),
      static_cast<unsigned long>(subscriptions.load()), static_cast<unsigned long>(notifications.load()), lastIssue.load());
  String result(json);
  result.remove(result.length() - 1);
  result += F(",\"b1\":");
  result += b1::diagnostics();
  result += '}';
  return result;
}

}  // namespace scale
