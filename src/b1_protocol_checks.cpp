// Build-time protocol checks use public, fixed reference fixtures, never user data.
#include "b1_protocol.h"
namespace {
constexpr b1::Packet kLive{0xaf,0x45,0xb2,0xed,0x08,0x00,0x02,0x80,0x01,0x88,0x38,0x4b,0x00,0x00,0x00,0x00,0x00,0x00,0x51,0x06};
constexpr b1::Packet kStored{0xaf,0x45,0x00,0x46,0xa4,0x82,0x6a,0x7a,0xee,0x08,0x80,0x00,0x01,0x27,0x02,0x00,0x00,0x00,0x54,0x04};
constexpr b1::Packet kTime{0xaf,0x45,0x16,0xba,0x90,0x80,0x6a,0x20,0,0,0,0,0,0,0,0,0,0,0x5f,0x09};
constexpr b1::Packet kAck{0xaf,0x45,0x12,0x54,0,5,0,0,0,0,0,0,0,0,0,0,0,0,0x5f,0x0a};
constexpr b1::Packet kProfile{0xaf,0x45,0x3f,0xd4,0x90,0x80,0x6a,0,1,0xaf,0xb6,0x17,0x1d,1,0x88,0x13,3,0,0x61,7};
constexpr bool equal(const b1::Packet &a, const b1::Packet &b) {
  for (size_t i = 0; i < 20; ++i) if (a[i] != b[i]) return false;
  return true;
}
constexpr auto live = b1::decode(kLive.data(), 20);
constexpr auto stored = b1::decode(kStored.data(), 20);
static_assert(live.kind == b1::Kind::Live && live.grams == 60850 && !live.locked);
static_assert(stored.kind == b1::Kind::Stored && stored.grams == 61050 && stored.resistance == 551 && stored.locked);
static_assert(stored.time == 1786946630u && stored.sequence == 0);
static_assert(equal(b1::timeSync(1786810554u), kTime));
static_assert(equal(b1::ack(0x54, 5), kAck));
static_assert(equal(b1::profile(0x3f, 1786810580u, 29, true, 5000), kProfile));
static_assert(b1::decode(kStored.data(), 19).kind == b1::Kind::Invalid);
constexpr bool rejectsCorruption() { auto p = kStored; p[7] ^= 1; return b1::decode(p.data(), 20).kind == b1::Kind::Invalid; }
static_assert(rejectsCorruption());
}  // namespace
