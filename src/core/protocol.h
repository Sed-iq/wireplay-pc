// Wireplay wire protocol v1: UDP realtime packets (see docs/PROTOCOL.md §4).
#pragma once

#include <cstddef>
#include <cstdint>

namespace wp::proto {

constexpr int kProtoVersion = 1;
constexpr uint8_t kMagic0 = 0x57;  // 'W'
constexpr uint8_t kMagic1 = 0x50;  // 'P'
constexpr uint8_t kPacketVersion = 1;

constexpr uint16_t kDefaultTcpPort = 47820;
constexpr uint16_t kDefaultUdpPort = 47821;
constexpr uint16_t kDefaultDiscoveryPort = 47822;

constexpr size_t kHeaderSize = 12;
constexpr size_t kInputSize = 66;
constexpr size_t kPingSize = 20;
constexpr size_t kVideoHeaderSize = 32;
constexpr size_t kMaxFragPayload = 1200;
constexpr size_t kMaxVideoPacket = kVideoHeaderSize + kMaxFragPayload;
constexpr uint32_t kMaxControlFrame = 65536;

constexpr const char kDiscoverProbe[] = "WPDISCOVER/1";
constexpr size_t kDiscoverProbeLen = 12;

enum class PacketType : uint8_t { Input = 0x01, Ping = 0x02, Pong = 0x03, Video = 0x10 };

namespace btn {
enum : uint32_t {
  South = 1u << 0,
  East = 1u << 1,
  West = 1u << 2,
  North = 1u << 3,
  L1 = 1u << 4,
  R1 = 1u << 5,
  L2 = 1u << 6,
  R2 = 1u << 7,
  Select = 1u << 8,
  Start = 1u << 9,
  L3 = 1u << 10,
  R3 = 1u << 11,
  Home = 1u << 12,
  Touchpad = 1u << 13,
  DpadUp = 1u << 14,
  DpadDown = 1u << 15,
  DpadLeft = 1u << 16,
  DpadRight = 1u << 17,
};
constexpr int kCount = 18;
constexpr uint32_t kValidMask = (1u << kCount) - 1u;
}  // namespace btn

namespace inflag {
enum : uint8_t {
  MotionValid = 1u << 0,
  Touch0Active = 1u << 1,
  Touch1Active = 1u << 2,
  AbsPointerActive = 1u << 3,
};
}

namespace mousebtn {
enum : uint8_t { Left = 1u << 0, Right = 1u << 1, Middle = 1u << 2 };
}

enum class VideoCodec : uint8_t { Jpeg = 1, H264 = 2 };

struct Header {
  PacketType type = PacketType::Input;
  uint8_t rawType = 0;
  uint32_t session = 0;
  uint32_t seq = 0;
};

struct InputPacket {
  uint32_t session = 0;
  uint32_t seq = 0;
  uint32_t buttons = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;
  uint8_t l2 = 0, r2 = 0;
  uint8_t flags = 0;
  uint8_t mouse_buttons = 0;
  int16_t gyro_x = 0, gyro_y = 0, gyro_z = 0;
  int16_t accel_x = 0, accel_y = 0, accel_z = 0;
  int32_t mouse_dx_total = 0, mouse_dy_total = 0, wheel_total = 0;
  uint16_t abs_x = 0, abs_y = 0;
  uint8_t touch0_id = 0, touch1_id = 0;
  uint16_t touch0_x = 0, touch0_y = 0, touch1_x = 0, touch1_y = 0;
};

// PING and PONG share the layout.
struct PingPacket {
  uint32_t session = 0;
  uint32_t seq = 0;
  uint64_t t = 0;
};

struct VideoFragment {
  uint32_t session = 0;
  uint32_t seq = 0;
  uint32_t frame_id = 0;
  uint32_t frame_size = 0;
  uint16_t frag_index = 0;
  uint16_t frag_count = 0;
  uint8_t codec = static_cast<uint8_t>(VideoCodec::Jpeg);
  uint8_t flags = 1;  // bit0 keyframe
  uint16_t width = 0, height = 0;
  uint16_t payload_len = 0;
  const uint8_t* payload = nullptr;  // decode: points into the datagram
};

// Little-endian helpers.
inline void putU16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
inline void putU32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
inline void putU64(uint8_t* p, uint64_t v) {
  for (int i = 0; i < 8; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
inline uint16_t getU16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}
inline uint32_t getU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline uint64_t getU64(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
  return v;
}

// Parses the 12-byte header; checks magic and version (not the session).
bool parseHeader(const uint8_t* data, size_t len, Header& out);

// Encoders return the number of bytes written (0 if `cap` is too small).
size_t encodeInput(const InputPacket& in, uint8_t* out, size_t cap);
size_t encodePing(PacketType type, const PingPacket& in, uint8_t* out, size_t cap);
size_t encodeVideoFragment(const VideoFragment& in, uint8_t* out, size_t cap);

// Decoders validate magic, version, type and exact length.
bool decodeInput(const uint8_t* data, size_t len, InputPacket& out);
bool decodePing(const uint8_t* data, size_t len, PacketType expected, PingPacket& out);
bool decodeVideoFragment(const uint8_t* data, size_t len, VideoFragment& out);

// Wrap-aware "is `incoming` newer than `last`" (§4.2).
inline bool seqNewer(uint32_t incoming, uint32_t last) {
  return static_cast<int32_t>(incoming - last) > 0;
}

// Wrap-aware difference between two running totals (§4.2 mouse/wheel totals).
inline int32_t totalDelta(int32_t newTotal, int32_t lastTotal) {
  return static_cast<int32_t>(static_cast<uint32_t>(newTotal) - static_cast<uint32_t>(lastTotal));
}

}  // namespace wp::proto
