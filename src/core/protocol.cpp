#include "core/protocol.h"

#include <cstring>

namespace wp::proto {
namespace {

void putHeader(uint8_t* p, PacketType type, uint32_t session, uint32_t seq) {
  p[0] = kMagic0;
  p[1] = kMagic1;
  p[2] = kPacketVersion;
  p[3] = static_cast<uint8_t>(type);
  putU32(p + 4, session);
  putU32(p + 8, seq);
}

inline void putI16(uint8_t* p, int16_t v) { putU16(p, static_cast<uint16_t>(v)); }
inline void putI32(uint8_t* p, int32_t v) { putU32(p, static_cast<uint32_t>(v)); }
inline int16_t getI16(const uint8_t* p) { return static_cast<int16_t>(getU16(p)); }
inline int32_t getI32(const uint8_t* p) { return static_cast<int32_t>(getU32(p)); }

}  // namespace

bool parseHeader(const uint8_t* data, size_t len, Header& out) {
  if (!data || len < kHeaderSize) return false;
  if (data[0] != kMagic0 || data[1] != kMagic1 || data[2] != kPacketVersion) return false;
  out.rawType = data[3];
  out.type = static_cast<PacketType>(data[3]);
  out.session = getU32(data + 4);
  out.seq = getU32(data + 8);
  return true;
}

size_t encodeInput(const InputPacket& in, uint8_t* out, size_t cap) {
  if (cap < kInputSize) return 0;
  uint8_t* p = out;
  putHeader(p, PacketType::Input, in.session, in.seq);
  putU32(p + 12, in.buttons);
  putI16(p + 16, in.lx);
  putI16(p + 18, in.ly);
  putI16(p + 20, in.rx);
  putI16(p + 22, in.ry);
  p[24] = in.l2;
  p[25] = in.r2;
  p[26] = in.flags;
  p[27] = in.mouse_buttons;
  putI16(p + 28, in.gyro_x);
  putI16(p + 30, in.gyro_y);
  putI16(p + 32, in.gyro_z);
  putI16(p + 34, in.accel_x);
  putI16(p + 36, in.accel_y);
  putI16(p + 38, in.accel_z);
  putI32(p + 40, in.mouse_dx_total);
  putI32(p + 44, in.mouse_dy_total);
  putI32(p + 48, in.wheel_total);
  putU16(p + 52, in.abs_x);
  putU16(p + 54, in.abs_y);
  p[56] = in.touch0_id;
  p[57] = in.touch1_id;
  putU16(p + 58, in.touch0_x);
  putU16(p + 60, in.touch0_y);
  putU16(p + 62, in.touch1_x);
  putU16(p + 64, in.touch1_y);
  return kInputSize;
}

bool decodeInput(const uint8_t* p, size_t len, InputPacket& out) {
  Header h;
  if (len != kInputSize || !parseHeader(p, len, h) || h.rawType != uint8_t(PacketType::Input))
    return false;
  out.session = h.session;
  out.seq = h.seq;
  out.buttons = getU32(p + 12);
  out.lx = getI16(p + 16);
  out.ly = getI16(p + 18);
  out.rx = getI16(p + 20);
  out.ry = getI16(p + 22);
  out.l2 = p[24];
  out.r2 = p[25];
  out.flags = p[26];
  out.mouse_buttons = p[27];
  out.gyro_x = getI16(p + 28);
  out.gyro_y = getI16(p + 30);
  out.gyro_z = getI16(p + 32);
  out.accel_x = getI16(p + 34);
  out.accel_y = getI16(p + 36);
  out.accel_z = getI16(p + 38);
  out.mouse_dx_total = getI32(p + 40);
  out.mouse_dy_total = getI32(p + 44);
  out.wheel_total = getI32(p + 48);
  out.abs_x = getU16(p + 52);
  out.abs_y = getU16(p + 54);
  out.touch0_id = p[56];
  out.touch1_id = p[57];
  out.touch0_x = getU16(p + 58);
  out.touch0_y = getU16(p + 60);
  out.touch1_x = getU16(p + 62);
  out.touch1_y = getU16(p + 64);
  return true;
}

size_t encodePing(PacketType type, const PingPacket& in, uint8_t* out, size_t cap) {
  if (cap < kPingSize) return 0;
  putHeader(out, type, in.session, in.seq);
  putU64(out + 12, in.t);
  return kPingSize;
}

bool decodePing(const uint8_t* p, size_t len, PacketType expected, PingPacket& out) {
  Header h;
  if (len != kPingSize || !parseHeader(p, len, h) || h.rawType != uint8_t(expected)) return false;
  out.session = h.session;
  out.seq = h.seq;
  out.t = getU64(p + 12);
  return true;
}

size_t encodeVideoFragment(const VideoFragment& in, uint8_t* out, size_t cap) {
  const size_t total = kVideoHeaderSize + in.payload_len;
  if (cap < total || in.payload_len > kMaxFragPayload) return 0;
  putHeader(out, PacketType::Video, in.session, in.seq);
  putU32(out + 12, in.frame_id);
  putU32(out + 16, in.frame_size);
  putU16(out + 20, in.frag_index);
  putU16(out + 22, in.frag_count);
  out[24] = in.codec;
  out[25] = in.flags;
  putU16(out + 26, in.width);
  putU16(out + 28, in.height);
  putU16(out + 30, in.payload_len);
  if (in.payload_len) std::memcpy(out + kVideoHeaderSize, in.payload, in.payload_len);
  return total;
}

bool decodeVideoFragment(const uint8_t* p, size_t len, VideoFragment& out) {
  Header h;
  if (len < kVideoHeaderSize || !parseHeader(p, len, h) || h.rawType != uint8_t(PacketType::Video))
    return false;
  out.session = h.session;
  out.seq = h.seq;
  out.frame_id = getU32(p + 12);
  out.frame_size = getU32(p + 16);
  out.frag_index = getU16(p + 20);
  out.frag_count = getU16(p + 22);
  out.codec = p[24];
  out.flags = p[25];
  out.width = getU16(p + 26);
  out.height = getU16(p + 28);
  out.payload_len = getU16(p + 30);
  if (len != kVideoHeaderSize + out.payload_len) return false;
  if (out.payload_len > kMaxFragPayload) return false;
  if (out.frag_count == 0 || out.frag_index >= out.frag_count) return false;
  // Every fragment except the last carries exactly kMaxFragPayload bytes.
  const uint64_t expectedCount =
      (static_cast<uint64_t>(out.frame_size) + kMaxFragPayload - 1) / kMaxFragPayload;
  if (out.frame_size == 0 || expectedCount != out.frag_count) return false;
  const bool last = out.frag_index + 1 == out.frag_count;
  const uint64_t expectedLen =
      last ? out.frame_size - static_cast<uint64_t>(out.frag_count - 1) * kMaxFragPayload
           : kMaxFragPayload;
  if (out.payload_len != expectedLen) return false;
  out.payload = p + kVideoHeaderSize;
  return true;
}

}  // namespace wp::proto
