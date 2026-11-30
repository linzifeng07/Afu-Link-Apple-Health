#pragma once

// AFU-BH-TZ-B1 wire protocol, adapted from Bruce Zhang's MIT-licensed
// OHealthDeviceBridge. See licenses/OHealthDeviceBridge-MIT.txt.
#include <array>
#include <cstddef>
#include <cstdint>

namespace b1 {
using Packet = std::array<uint8_t, 20>;
constexpr uint8_t kAlgorithm = 0xb1;
enum class Kind { Invalid, Live, Stored, Impedance, Chunk, Ack, Control };
struct Frame {
  Kind kind = Kind::Invalid;
  uint32_t grams = 0;
  uint32_t time = 0;
  uint16_t resistance = 0;
  uint8_t sequence = 0;
  bool locked = false;
};

constexpr uint32_t le32(const uint8_t *p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
constexpr uint16_t le16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
constexpr uint8_t checksum(const uint8_t *p) {
  unsigned sum = 0;
  for (size_t i = 2; i < 19; ++i) sum += p[i];
  return sum & 0x1f;
}
constexpr Frame decode(const uint8_t *p, size_t size) {
  if (size != 20 || p[0] != 0xaf || p[1] != 0x45 || checksum(p) != (p[19] & 0x1f)) return {};
  Frame frame;
  if (p[18] == 0x51) {
    const uint32_t flags = le32(p + 2);
    frame.kind = Kind::Live;
    frame.grams = flags & 0x3ffff;
    frame.locked = (flags >> 31) != 0;
  } else if (p[18] == 0x54) {
    const uint32_t flags = le32(p + 7);
    frame.kind = Kind::Stored;
    frame.grams = flags & 0x3ffff;
    frame.locked = (flags >> 31) != 0;
    frame.time = le32(p + 3);
    frame.resistance = le16(p + 13);
    frame.sequence = (p[2] >> 2) & 0x3f;
  } else if (p[18] == 0x52) {
    frame.kind = Kind::Impedance;
    frame.resistance = p[2] == 1 ? le16(p + 4) : 0;
  } else if (p[18] == 0x5f) {
    frame.kind = p[2] == 0x14 ? Kind::Chunk : p[2] == 0x12 ? Kind::Ack : Kind::Control;
  }
  return frame;
}
constexpr Packet finish(Packet packet) { packet[19] = checksum(packet.data()); return packet; }
constexpr Packet command(uint8_t sub, uint8_t wire) {
  Packet packet{};
  packet[0] = 0xaf; packet[1] = 0x45; packet[2] = sub; packet[18] = wire;
  return packet;
}
constexpr void putTime(Packet &packet, uint32_t time) {
  for (size_t i = 0; i < 4; ++i) packet[3 + i] = time >> (8 * i);
}
constexpr Packet timeSync(uint32_t time) {
  auto packet = command(0x16, 0x5f);
  putTime(packet, time);
  packet[7] = 0x20;
  return finish(packet);
}
constexpr Packet syncRequest(bool second) {
  return finish(second
      ? Packet{0xaf,0x45,0x04,0x01,0x03,0xa5,0xf8,0x11,0x1d,0x02,0x00,0x04,0xb4,0xc6,0x1b,0x1d,0x01,0x00,0x62,0x00}
      : Packet{0xaf,0x45,0x04,0x00,0x01,0xaf,0xb6,0x17,0x1d,0x01,0x00,0x02,0xb4,0xc6,0x1b,0x56,0x01,0x00,0x62,0x00});
}
constexpr Packet profile(uint8_t variant, uint32_t time, uint8_t age, bool male, uint16_t targetCentiKg) {
  auto packet = command(variant, 0x61);
  putTime(packet, time);
  packet[8] = 1;
  packet[9] = 0xaf;
  packet[10] = variant == 0x8e ? 0xde : (variant == 0x5b || variant == 0x68) ? 0xd9 : 0xb6;
  packet[11] = 0x17;
  packet[12] = age;
  packet[13] = male ? 1 : 0;
  packet[14] = targetCentiKg & 0xff;
  packet[15] = targetCentiKg >> 8;
  packet[16] = 3;
  return finish(packet);
}
constexpr Packet ack(uint8_t wire, uint8_t sequence = 0) {
  auto packet = command(0x12, 0x5f);
  packet[3] = wire; packet[5] = sequence;
  return finish(packet);
}
constexpr Packet chunkRequest() { return finish(command(0x14, 0x5f)); }
}  // namespace b1
