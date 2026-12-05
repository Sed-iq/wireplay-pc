// Remap tables and pad value conversions.
#include <doctest/doctest.h>

#include "core/pad_mapping.h"

using namespace wp;
namespace btn = wp::proto::btn;

TEST_CASE("identity remap is a no-op") {
  RemapTable t;
  CHECK(t.isIdentity());
  CHECK(t.apply(0x3FFFF) == 0x3FFFF);
  CHECK(t.apply(btn::South | btn::DpadLeft) == (btn::South | btn::DpadLeft));
}

TEST_CASE("remap swaps, merges and disables bits") {
  RemapTable t;
  t.map[0] = 1;   // south -> east
  t.map[1] = 0;   // east -> south
  t.map[13] = 8;  // touchpad -> select
  t.map[12] = -1; // home disabled
  CHECK_FALSE(t.isIdentity());
  CHECK(t.apply(btn::South) == btn::East);
  CHECK(t.apply(btn::East) == btn::South);
  CHECK(t.apply(btn::Touchpad) == btn::Select);
  CHECK(t.apply(btn::Touchpad | btn::Select) == btn::Select);
  CHECK(t.apply(btn::Home) == 0);
}

TEST_CASE("button ids round trip") {
  for (int i = 0; i < btn::kCount; ++i) CHECK(buttonFromId(buttonId(i)) == i);
  CHECK(buttonFromId("nope") == -1);
  CHECK(std::string(buttonLabel(0, PadType::DS4)) == "Cross");
  CHECK(std::string(buttonLabel(2, PadType::X360)) == "X");
}

TEST_CASE("stick and trigger conversions") {
  CHECK(padconv::stickToU8(-32768) == 0);
  CHECK(padconv::stickToU8(0) == 128);
  CHECK(padconv::stickToU8(32767) == 255);
  CHECK(padconv::flipAxis(-32768) == 32767);
  CHECK(padconv::flipAxis(32767) == -32767);
  CHECK(padconv::flipAxis(0) == 0);
  CHECK(padconv::trigger(0, true) == 255);
  CHECK(padconv::trigger(200, true) == 200);
  CHECK(padconv::trigger(40, false) == 40);
  CHECK(padconv::accelToEvdev(4096) == 8192);  // 1 g at hid-playstation resolution
  CHECK(padconv::gyroToEvdev(16) == 1024);     // 1 deg/s
  CHECK(padconv::accelToDs4Raw(30000) == 32767);
  CHECK(padconv::accelToDs4Raw(-4096) == -8192);
}

TEST_CASE("d-pad hat values") {
  CHECK(padconv::hatX(btn::DpadLeft) == -1);
  CHECK(padconv::hatX(btn::DpadRight) == 1);
  CHECK(padconv::hatY(btn::DpadUp) == -1);
  CHECK(padconv::hatY(btn::DpadDown) == 1);
  CHECK(padconv::hatX(btn::DpadLeft | btn::DpadRight) == 0);
  CHECK(padconv::ds4Hat(0) == 8);
  CHECK(padconv::ds4Hat(btn::DpadUp) == 0);
  CHECK(padconv::ds4Hat(btn::DpadUp | btn::DpadRight) == 1);
  CHECK(padconv::ds4Hat(btn::DpadRight) == 2);
  CHECK(padconv::ds4Hat(btn::DpadDown) == 4);
  CHECK(padconv::ds4Hat(btn::DpadLeft | btn::DpadUp) == 7);
}

TEST_CASE("pad state from an INPUT packet") {
  proto::InputPacket in;
  in.buttons = btn::South | (1u << 20);  // reserved bit must be ignored
  in.lx = 100;
  in.ly = -200;
  in.l2 = 9;
  in.flags = proto::inflag::MotionValid | proto::inflag::Touch1Active;
  in.gyro_x = 5;
  in.accel_y = 4096;
  in.touch1_id = 200;  // 7-bit ids
  in.touch1_x = 5000;  // clamped
  in.touch1_y = 300;
  RemapTable t;
  PadState s = padStateFromInput(in, t, true);
  CHECK(s.buttons == btn::South);
  CHECK(s.lx == 100);
  CHECK(s.ly == -200);
  CHECK(s.motionValid);
  CHECK(s.gyro[0] == 5);
  CHECK(s.accel[1] == 4096);
  CHECK_FALSE(s.touch[0].active);
  CHECK(s.touch[1].active);
  CHECK(s.touch[1].id == (200 & 0x7F));
  CHECK(s.touch[1].x == kTouchMaxX);
  PadState noMotion = padStateFromInput(in, t, false);
  CHECK_FALSE(noMotion.motionValid);
  CHECK(noMotion.gyro[0] == 0);
  CHECK(noMotion.sameControls(s));
  CHECK(noMotion != s);
}
