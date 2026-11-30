#include "health_sync.h"
#include "history.h"
#include <Preferences.h>
#include <WebServer.h>
#include <esp_system.h>
#include <cstring>
#include <ctime>

namespace health_sync {
namespace {
constexpr uint32_t kVersion = 1;
constexpr uint32_t kReviewDelay = 120;
struct State {
  uint32_t version = kVersion;
  uint32_t cursor = 0;
  uint32_t inFlight = 0;
  uint32_t claimedAt = 0;
  char ticket[33]{};
  char lastAck[33]{};
};
State state;
Preferences prefs;
bool ready = false;

bool persist(const State &next) {
  if (!ready || prefs.putBytes("state", &next, sizeof(next)) != sizeof(next)) return false;
  state = next;
  return true;
}
void respond(WebServer &web, int code, const String &json) {
  web.sendHeader("Cache-Control", "no-store");
  web.send( code, "application/json", json);
}
bool canReview() {
  const time_t now = time(nullptr);
  return state.inFlight && now >= scale::kClockReady &&
      now >= static_cast<time_t>(state.claimedAt) + kReviewDelay;
}
bool completed(const char *ticket) { return ticket[0] && std::strcmp(ticket, state.lastAck) == 0; }
bool finishClaim() {
  State next = state;
  next.cursor = next.inFlight;
  std::memcpy(next.lastAck, next.ticket, sizeof(next.lastAck));
  next.inFlight = 0; next.claimedAt = 0; next.ticket[0] = '\0';
  return persist(next);
}
void status(WebServer &web) {
  String json = R"({"ready":)";
  json += ready ? "true" : "false";
  json += R"(,"inProgress":)"; json += state.inFlight ? "true" : "false";
  json += R"(,"needsReview":)"; json += canReview() ? "true" : "false";
  json += R"(,"hasSynced":)"; json += state.cursor ? "true" : "false";
  json += '}';
  respond(web, ready ? 200 : 503, json);
}
void claim(WebServer &web) {
  if (!ready) { respond(web, 503, R"({"ready":false,"error":"storage_unavailable"})"); return; }
  if (state.inFlight) {
    respond(web, 200, canReview() ? R"({"ready":false,"result":"review","ticket":"","needsReview":true})" : R"({"ready":false,"result":"busy","ticket":"","inProgress":true})");
    return;
  }
  uint32_t id = 0;
  scale::Record record;
  if (!history::nextForHealth(state.cursor, id, record)) {
    respond(web, 200, R"({"ready":false,"result":"empty","ticket":"","needsReview":false})"); return;
  }
  const time_t now = time(nullptr);
  if (now < scale::kClockReady || record.time > static_cast<uint32_t>(now) + 86400) {
    respond(web, 503, R"({"ready":false,"error":"clock_not_ready"})"); return;
  }
  const time_t measured = record.time;
  struct tm utc {};
  char date[24]{};
  if (!gmtime_r(&measured, &utc) || !strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", &utc)) {
    respond(web, 503, R"({"ready":false,"error":"invalid_measurement_time"})"); return;
  }
  State next = state;
  next.inFlight = id;
  next.claimedAt = static_cast<uint32_t>(now);
  uint8_t random[16];
  esp_fill_random(random, sizeof(random));
  constexpr char hex[] = "0123456789abcdef";
  for (size_t i = 0; i < sizeof(random); ++i) {
    next.ticket[2 * i] = hex[random[i] >> 4]; next.ticket[2 * i + 1] = hex[random[i] & 15];
  }
  next.ticket[32] = '\0';
  // Reserve durably before returning a measurement. An interrupted attempt is
  // held for review, never automatically re-issued with an ambiguous Health write.
  if (!persist(next)) { respond(web, 503, R"({"ready":false,"error":"storage_unavailable"})"); return; }
  char json[240];
  snprintf(json, sizeof(json),
      "{\"ready\":true,\"result\":\"record\",\"weight\":%u.%02u,\"date\":\"%s\",\"ticket\":\"%s\"}",
      record.centiKg / 100, record.centiKg % 100, date, state.ticket);
  respond(web, 200, json);
}
void ack(WebServer &web) {
  const String ticket = web.arg("ticket");
  if (!ready) { respond(web, 503, R"({"ok":false,"error":"storage_unavailable"})"); return; }
  if (ticket.length() != 32) { respond(web, 400, R"({"ok":false,"error":"invalid_ticket"})"); return; }
  if (completed(ticket.c_str())) { respond(web, 200, R"({"ok":true,"alreadyConfirmed":true})"); return; }
  if (!state.inFlight || ticket != state.ticket) { respond(web, 409, R"({"ok":false,"error":"ticket_mismatch"})"); return; }
  const bool okay = finishClaim();
  respond(web, okay ? 200 : 503, okay ? R"({"ok":true})" : R"({"ok":false})");
}
void review(WebServer &web) {
  if (!ready || !canReview()) { respond(web, 409, R"({"ok":false,"error":"not_ready_for_review"})"); return; }
  const String action = web.arg("action");
  bool okay = false;
  if (action == "confirmed") {
    okay = finishClaim();
  } else if (action == "retry") {
    State next = state;
    next.inFlight = 0; next.claimedAt = 0; next.ticket[0] = '\0';
    okay = persist(next);
  } else {
    respond(web, 400, R"({"ok":false,"error":"invalid_action"})"); return;
  }
  respond(web, okay ? 200 : 503, okay ? R"({"ok":true})" : R"({"ok":false})");
}
}  // namespace
bool begin() {
  if (!prefs.begin("apple-health", false)) return false;
  const size_t size = prefs.getBytesLength("state");
  if (size && (size != sizeof(state) || prefs.getBytes("state", &state, sizeof(state)) != sizeof(state) || state.version != kVersion)) return false;
  state.ticket[32] = state.lastAck[32] = '\0';
  ready = true;
  return true;
}
void routes(WebServer &web) {
  web.on("/api/health/status", HTTP_GET, [&web] { status(web); });
  web.on("/api/health/claim", HTTP_POST, [&web] { claim(web); });
  web.on("/api/health/ack", HTTP_POST, [&web] { ack(web); });
  web.on("/api/health/review", HTTP_POST, [&web] { review(web); });
}
}  // namespace health_sync
