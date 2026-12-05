#include "core/pad_mapping.h"

#include <cstring>

namespace wp {

using namespace proto;

const char* padTypeId(PadType t) { return t == PadType::DS4 ? "ds4" : "x360"; }
const char* padTypeLabel(PadType t) { return t == PadType::DS4 ? "DualShock 4" : "Xbox 360"; }

std::optional<PadType> parsePadType(const std::string& s) {
  if (s == "ds4") return PadType::DS4;
  if (s == "x360") return PadType::X360;
  return std::nullopt;
}

bool PadState::sameControls(const PadState& o) const {
  if (buttons != o.buttons || lx != o.lx || ly != o.ly || rx != o.rx || ry != o.ry || l2 != o.l2 ||
      r2 != o.r2)
    return false;
  for (int i = 0; i < 2; ++i) {
    if (touch[i].active != o.touch[i].active) return false;
    if (touch[i].active && (touch[i].id != o.touch[i].id || touch[i].x != o.touch[i].x ||
                            touch[i].y != o.touch[i].y))
      return false;
  }
  return true;
}

bool PadState::operator==(const PadState& o) const {
  if (!sameControls(o) || motionValid != o.motionValid) return false;
  if (!motionValid) return true;
  return std::memcmp(gyro, o.gyro, sizeof(gyro)) == 0 &&
         std::memcmp(accel, o.accel, sizeof(accel)) == 0;
}

RemapTable::RemapTable() {
  for (int i = 0; i < btn::kCount; ++i) map[static_cast<size_t>(i)] = static_cast<int8_t>(i);
}

bool RemapTable::isIdentity() const {
  for (int i = 0; i < btn::kCount; ++i)
    if (map[static_cast<size_t>(i)] != i) return false;
  return true;
}

uint32_t RemapTable::apply(uint32_t buttons) const {
  uint32_t out = 0;
  for (int i = 0; i < btn::kCount; ++i) {
    if (!(buttons & (1u << i))) continue;
    const int t = map[static_cast<size_t>(i)];
    if (t >= 0 && t < btn::kCount) out |= 1u << t;
  }
  return out;
}

namespace {
struct ButtonName {
  const char* id;
  const char* sony;
  const char* xbox;
};
const ButtonName kButtonNames[btn::kCount] = {
    {"south", "Cross", "A"},         {"east", "Circle", "B"},
    {"west", "Square", "X"},         {"north", "Triangle", "Y"},
    {"l1", "L1", "LB"},              {"r1", "R1", "RB"},
    {"l2", "L2", "LT"},              {"r2", "R2", "RT"},
    {"select", "Share", "Back"},     {"start", "Options", "Start"},
    {"l3", "L3", "LS"},              {"r3", "R3", "RS"},
    {"home", "PS", "Guide"},         {"touchpad", "Touchpad", "Touchpad"},
    {"dpad_up", "D-pad up", "D-pad up"},       {"dpad_down", "D-pad down", "D-pad down"},
    {"dpad_left", "D-pad left", "D-pad left"}, {"dpad_right", "D-pad right", "D-pad right"},
};
}  // namespace

const char* buttonId(int bit) {
  return (bit >= 0 && bit < btn::kCount) ? kButtonNames[bit].id : "none";
}

const char* buttonLabel(int bit, PadType type) {
  if (bit < 0 || bit >= btn::kCount) return "None";
  return type == PadType::DS4 ? kButtonNames[bit].sony : kButtonNames[bit].xbox;
}

int buttonFromId(const std::string& id) {
  for (int i = 0; i < btn::kCount; ++i)
    if (id == kButtonNames[i].id) return i;
  return -1;
}

PadState padStateFromInput(const InputPacket& in, const RemapTable& remap, bool allowMotion) {
  PadState s;
  s.buttons = remap.apply(in.buttons & btn::kValidMask);
  s.lx = in.lx;
  s.ly = in.ly;
  s.rx = in.rx;
  s.ry = in.ry;
  s.l2 = in.l2;
  s.r2 = in.r2;
  if (allowMotion && (in.flags & inflag::MotionValid)) {
    s.motionValid = true;
    s.gyro[0] = in.gyro_x;
    s.gyro[1] = in.gyro_y;
    s.gyro[2] = in.gyro_z;
    s.accel[0] = in.accel_x;
    s.accel[1] = in.accel_y;
    s.accel[2] = in.accel_z;
  }
  auto clampX = [](uint16_t v) { return v > kTouchMaxX ? kTouchMaxX : v; };
  auto clampY = [](uint16_t v) { return v > kTouchMaxY ? kTouchMaxY : v; };
  if (in.flags & inflag::Touch0Active) {
    s.touch[0].active = true;
    s.touch[0].id = static_cast<uint8_t>(in.touch0_id & 0x7F);
    s.touch[0].x = clampX(in.touch0_x);
    s.touch[0].y = clampY(in.touch0_y);
  }
  if (in.flags & inflag::Touch1Active) {
    s.touch[1].active = true;
    s.touch[1].id = static_cast<uint8_t>(in.touch1_id & 0x7F);
    s.touch[1].x = clampX(in.touch1_x);
    s.touch[1].y = clampY(in.touch1_y);
  }
  return s;
}

namespace padconv {
int ds4Hat(uint32_t b) {
  const bool up = b & btn::DpadUp, down = b & btn::DpadDown;
  const bool left = b & btn::DpadLeft, right = b & btn::DpadRight;
  const int x = (right ? 1 : 0) - (left ? 1 : 0);
  const int y = (down ? 1 : 0) - (up ? 1 : 0);
  if (x == 0 && y == -1) return 0;
  if (x == 1 && y == -1) return 1;
  if (x == 1 && y == 0) return 2;
  if (x == 1 && y == 1) return 3;
  if (x == 0 && y == 1) return 4;
  if (x == -1 && y == 1) return 5;
  if (x == -1 && y == 0) return 6;
  if (x == -1 && y == -1) return 7;
  return 8;
}
}  // namespace padconv

}  // namespace wp
