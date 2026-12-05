// Controller state model, remap tables and the value conversions shared by
// the Linux (evdev) and Windows (ViGEm) virtual pad backends.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

#include "core/protocol.h"

namespace wp {

enum class PadType { DS4, X360 };

const char* padTypeId(PadType t);           // "ds4" / "x360"
const char* padTypeLabel(PadType t);        // "DualShock 4" / "Xbox 360"
std::optional<PadType> parsePadType(const std::string& s);

struct TouchPoint {
  bool active = false;
  uint8_t id = 0;
  uint16_t x = 0, y = 0;  // 0..1919, 0..941
};

// Full controller state after the remap table was applied.
struct PadState {
  uint32_t buttons = 0;  // proto::btn bits
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;  // + = right / down
  uint8_t l2 = 0, r2 = 0;
  bool motionValid = false;
  int16_t gyro[3] = {0, 0, 0};   // 1/16 deg/s, SDL axes
  int16_t accel[3] = {0, 0, 0};  // 1/4096 g, SDL axes
  TouchPoint touch[2];

  bool sameControls(const PadState& o) const;  // ignores motion
  bool operator==(const PadState& o) const;
  bool operator!=(const PadState& o) const { return !(*this == o); }
};

constexpr uint16_t kTouchMaxX = 1919;
constexpr uint16_t kTouchMaxY = 941;

// Per-player remap: physical bit -> virtual bit (-1 = disabled).
struct RemapTable {
  std::array<int8_t, proto::btn::kCount> map{};
  RemapTable();  // identity
  bool isIdentity() const;
  uint32_t apply(uint32_t buttons) const;
};

const char* buttonId(int bit);                   // "south", "l1", ...
const char* buttonLabel(int bit, PadType type);  // "Cross", "A", ...
int buttonFromId(const std::string& id);         // -1 if unknown

// Builds the PadState from an INPUT packet (remap applied, motion optional).
PadState padStateFromInput(const proto::InputPacket& in, const RemapTable& remap,
                           bool allowMotion);

namespace padconv {
// i16 stick (-32768..32767) -> 0..255, 128 = centre.
inline uint8_t stickToU8(int16_t v) { return static_cast<uint8_t>((static_cast<int>(v) + 32768) >> 8); }
// Y axis for APIs where + = up (XInput): negate with saturation.
inline int16_t flipAxis(int16_t v) { return v == -32768 ? int16_t(32767) : static_cast<int16_t>(-v); }
inline int hatX(uint32_t b) {
  return ((b & proto::btn::DpadRight) ? 1 : 0) - ((b & proto::btn::DpadLeft) ? 1 : 0);
}
inline int hatY(uint32_t b) {
  return ((b & proto::btn::DpadDown) ? 1 : 0) - ((b & proto::btn::DpadUp) ? 1 : 0);
}
// Trigger value: analog, forced to full when the digital bit is set but the
// analog value is low (e.g. a remapped digital button).
inline uint8_t trigger(uint8_t analog, bool digital) {
  return (digital && analog < 128) ? uint8_t(255) : analog;
}
// DS4 HID d-pad hat value: 0 = N, clockwise, 8 = neutral.
int ds4Hat(uint32_t buttons);
// hid-playstation evdev motion units: accel 8192/g, gyro 1024 per deg/s.
inline int32_t accelToEvdev(int16_t a) { return static_cast<int32_t>(a) * 2; }
inline int32_t gyroToEvdev(int16_t g) { return static_cast<int32_t>(g) * 64; }
// DS4 raw report units: accel 8192/g (i16, saturated), gyro 16 per deg/s.
inline int16_t accelToDs4Raw(int16_t a) {
  int v = static_cast<int>(a) * 2;
  return static_cast<int16_t>(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}
inline int16_t gyroToDs4Raw(int16_t g) { return g; }
}  // namespace padconv

}  // namespace wp
