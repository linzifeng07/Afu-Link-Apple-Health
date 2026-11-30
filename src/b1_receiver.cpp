// AFU-BH-TZ-B1 transport and session, based on the MIT-licensed
// OHealthDeviceBridge protocol research; see licenses/OHealthDeviceBridge-MIT.txt.
#include "b1_receiver.h"
#include "b1_protocol.h"
#include "history.h"
#include "scale_ble.h"
#include "ha_http.h"
#include <BLEDevice.h>
#include <atomic>
#include <cstring>
#include <ctime>
#include <vector>

namespace b1 {
namespace {
const BLEUUID kWrite("af000002-9f2d-4c8a-8d6f-6a7b45f90000");
QueueHandle_t incoming = nullptr;
std::atomic<bool> accepting{false};
std::atomic<uint32_t> packets{0}, invalid{0}, overflow{0}, saved{0}, duplicates{0}, writeFailures{0};
std::atomic<const char *> issue{"none"}, phase{"idle"};

uint32_t clockNow() {
  const time_t value = time(nullptr);
  return value >= scale::kClockReady ? static_cast<uint32_t>(value) : 0;
}

void notification(BLERemoteCharacteristic *, uint8_t *data, size_t size, bool) {
  if (!accepting) return;
  if (!size || size % 20) { ++invalid; return; }
  for (size_t offset = 0; offset < size; offset += 20) {
    Packet packet;
    std::memcpy(packet.data(), data + offset, packet.size());
    if (decode(packet.data(), packet.size()).kind == Kind::Invalid) { ++invalid; continue; }
    ++packets;
    if (xQueueSend(incoming, &packet, 0) != pdPASS) ++overflow;
  }
}

bool store(const Frame &frame, const scale::Profile &profile, bool live = false) {
  const uint32_t current = clockNow();
  if (!frame.grams || frame.time < scale::kClockReady || !current || frame.time > current + 86400) {
    issue = "record_time_or_weight_invalid";
    return false;
  }
  scale::Record record;
  record.time = frame.time;
  record.grams = frame.grams;
  record.centiKg = (frame.grams + 5) / 10;
  record.algorithm = kAlgorithm;
  record.source = live ? scale::RecordSource::Live : scale::RecordSource::ScaleHistory;
  record.heightCm = profile.valid() ? profile.heightCm : 0;
  if (frame.resistance) { record.adcCount = 1; record.adc[0] = frame.resistance; }
  const auto result = history::append(record, profile);
  if (result == history::AppendResult::Failed) { issue = "storage_failed"; return false; }
  if (result == history::AppendResult::Duplicate) { ++duplicates; return true; }
  ++saved;
  Serial.println("Scale: measurement saved");
  ha_http::enqueueMeasurement(record, profile);
  return true;
}
}  // namespace

bool receive(BLEClient &client, void (*onSubscribed)()) {
  issue = "none";
  phase = "discovering";
  if (!incoming) incoming = xQueueCreate(64, sizeof(Packet));
  if (!incoming) { issue = "queue_unavailable"; return false; }
  xQueueReset(incoming);
  auto *services = client.getServices();
  if (!services) { issue = "services_unavailable"; return false; }
  BLERemoteCharacteristic *writer = nullptr;
  std::vector<BLERemoteCharacteristic *> channels;
  for (const auto &entry : *services) {
    auto *characteristics = entry.second->getCharacteristics();
    if (!characteristics) continue;
    for (const auto &item : *characteristics) {
      auto *characteristic = item.second;
      if (characteristic->getUUID() == kWrite) writer = characteristic;
      if (characteristic->canNotify() || characteristic->canIndicate()) channels.push_back(characteristic);
    }
  }
  if (!writer || (!writer->canWrite() && !writer->canWriteNoResponse())) { issue = "write_channel_missing"; return false; }
  accepting = true;
  bool subscribed = false;
  for (auto *channel : channels) {
    if (channel->subscribe(channel->canNotify(), notification)) subscribed = true;
  }
  if (!subscribed) { accepting = false; issue = "subscription_failed"; return false; }
  onSubscribed();
  Serial.println("Scale: subscribed to B1 notifications");

  const auto send = [&](Packet packet) {
    if (!client.isConnected() || !writer->writeValue(packet.data(), packet.size(), !writer->canWriteNoResponse())) {
      ++writeFailures; issue = "write_failed"; return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    return true;
  };
  const auto sync = [&]() {
    const uint32_t clock = clockNow();
    if (!clock) { issue = "clock_not_ready"; return false; }
    return send(timeSync(clock)) && send(syncRequest(false)) && send(syncRequest(true));
  };
  uint32_t lastWeight = 0;
  const auto sendProfile = [&](uint8_t variant) {
    const auto info = scale::getProfile();
    if (!info.valid()) { issue = "profile_required"; return false; }
    // The Web UI has no target-weight setting. Zero denotes an unspecified goal;
    // after a live frame, use the current reading as the neutral protocol value.
    return send(profile(variant, clockNow(), info.age, info.sex == 1, (lastWeight + 5) / 10));
  };

  phase = "handshake";
  bool okay = sync();
  bool historyRequested = false;
  if (okay && scale::getProfile().valid()) historyRequested = sendProfile(0x8e);
  if (!scale::getProfile().valid()) issue = "profile_required";
  bool liveSeen = false, profileSent = false, locked = false, historyRetried = false;
  bool committing = false, draining = false, matchingStored = false, fallbackSaved = false;
  uint32_t weighStart = 0, stableTime = 0, stableWeight = 0, commitAt = 0, drainAt = 0;
  uint32_t lastFrameAt = millis();
  const uint32_t startedAt = millis();
  phase = "idle_history";
  while (okay && client.isConnected() && millis() - startedAt < 180000) {
    const uint32_t clock = clockNow();
    if (!liveSeen && !historyRequested && scale::getProfile().valid()) historyRequested = sendProfile(0x8e);
    Packet packet;
    if (xQueueReceive(incoming, &packet, pdMS_TO_TICKS(40)) == pdPASS) {
      lastFrameAt = millis();
      const auto frame = decode(packet.data(), packet.size());
      if (frame.kind == Kind::Stored) {
        // Persist before acknowledging: a storage error must not consume a scale record.
        if (!store(frame, scale::getProfile())) { okay = false; break; }
        okay = send(ack(0x54, frame.sequence));
        if (!liveSeen && !historyRetried && scale::getProfile().valid()) {
          historyRetried = true;
          okay = okay && sendProfile(0x8e);
        }
        const uint32_t deltaTime = clock > frame.time ? clock - frame.time : frame.time - clock;
        const uint32_t deltaWeight = stableWeight > frame.grams ? stableWeight - frame.grams : frame.grams - stableWeight;
        if (locked && weighStart && frame.time + 60 >= weighStart && deltaTime <= 600 && deltaWeight <= 1000) {
          matchingStored = true;
          if (committing && !draining) {
            draining = true; drainAt = millis(); phase = "draining_history";
            okay = okay && sync() && sendProfile(0x8e);
          }
        }
      } else if (frame.kind == Kind::Live && frame.grams) {
        if (!liveSeen) { liveSeen = true; weighStart = clock; phase = "live"; }
        lastWeight = frame.grams;
        if (!profileSent && scale::getProfile().valid()) profileSent = sendProfile(0x3f);
        if (frame.locked && !locked) {
          locked = true; stableTime = clock; stableWeight = frame.grams; phase = "waiting_step_off";
          okay = send(ack(0x51));
        }
      } else if (frame.kind == Kind::Chunk) {
        okay = send(ack(0x14));
      } else if (frame.kind == Kind::Impedance) {
        okay = send(ack(0x52));
        if (committing && !matchingStored && scale::getProfile().valid()) okay = okay && sendProfile(0x68) && sync();
      }
    }
    const uint32_t idleFor = millis() - lastFrameAt;
    if (locked && !committing && idleFor >= 2000 && scale::getProfile().valid()) {
      committing = true; commitAt = millis(); phase = "committing";
      okay = sync() && sendProfile(0x4b) && sendProfile(0x5b) && send(chunkRequest());
    }
    if (draining && (idleFor >= 2000 || millis() - drainAt >= 15000)) break;
    if (committing && !draining && millis() - commitAt >= 15000) {
      if (!matchingStored) {
        Frame fallback;
        fallback.grams = stableWeight; fallback.time = stableTime;
        okay = store(fallback, scale::getProfile(), true);
        fallbackSaved = okay;
        phase = "stable_weight_fallback";
      }
      break;
    }
    if (!locked && idleFor >= 25000) break;
  }
  if (locked && !matchingStored && !fallbackSaved && !client.isConnected()) {
    Frame fallback;
    fallback.grams = stableWeight; fallback.time = stableTime;
    okay = store(fallback, scale::getProfile(), true);
  }
  accepting = false;
  // Closing the BLE connection removes subscriptions; no additional write is
  // attempted here if the scale already powered itself off.
  phase = "idle";
  return okay;
}

String diagnostics() {
  char json[380];
  snprintf(json, sizeof(json),
      "{\"phase\":\"%s\",\"packets\":%lu,\"invalid\":%lu,\"overflow\":%lu,"
      "\"saved\":%lu,\"duplicates\":%lu,\"writeFailures\":%lu,\"issue\":\"%s\"}",
      phase.load(), static_cast<unsigned long>(packets.load()), static_cast<unsigned long>(invalid.load()),
      static_cast<unsigned long>(overflow.load()), static_cast<unsigned long>(saved.load()),
      static_cast<unsigned long>(duplicates.load()), static_cast<unsigned long>(writeFailures.load()), issue.load());
  return String(json);
}
}  // namespace b1
