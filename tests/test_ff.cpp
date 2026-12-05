// Force-feedback bookkeeping (what the uinput backend turns into rumble).
#include <doctest/doctest.h>

#include "core/ff_tracker.h"

using wp::FfEffectParams;
using wp::FfTracker;

namespace {
FfEffectParams rumble(uint16_t strong, uint16_t weak, uint32_t len = 0, uint32_t delay = 0) {
  FfEffectParams p;
  p.kind = FfEffectParams::Kind::Rumble;
  p.strong = strong;
  p.weak = weak;
  p.lengthMs = len;
  p.delayMs = delay;
  return p;
}
}  // namespace

TEST_CASE("upload alone does nothing; play starts, stop ends") {
  FfTracker ff;
  REQUIRE(ff.upload(0, rumble(0xFFFF, 0x8000), 0));
  CHECK(ff.current(10).strong == 0);
  ff.play(0, 1, 100);
  auto o = ff.current(100);
  CHECK(o.strong == 0xFFFF);
  CHECK(o.weak == 0x8000);
  ff.play(0, 0, 200);
  CHECK(ff.current(200).strong == 0);
}

TEST_CASE("replay length and delay") {
  FfTracker ff;
  ff.upload(1, rumble(0x4000, 0x2000, 300, 50), 0);
  ff.play(1, 1, 1000);
  CHECK(ff.current(1020).strong == 0);       // still in the delay
  CHECK(ff.nextChangeMs(1020) == 1050);
  CHECK(ff.current(1060).strong == 0x4000);  // playing
  CHECK(ff.nextChangeMs(1060) == 1350);
  CHECK(ff.current(1349).weak == 0x2000);
  CHECK(ff.current(1350).strong == 0);       // length over
  CHECK(ff.nextChangeMs(1400) == -1);
  // Repeat count 3: delay + 3 * length + 2 more delays.
  ff.play(1, 3, 2000);
  CHECK(ff.current(2000 + 50 + 3 * 300 + 2 * 50 - 1).strong == 0x4000);
  CHECK(ff.current(2000 + 50 + 3 * 300 + 2 * 50).strong == 0);
}

TEST_CASE("effects combine with saturation, gain scales") {
  FfTracker ff;
  ff.upload(0, rumble(0xC000, 0x1000), 0);
  ff.upload(1, rumble(0xC000, 0x1000), 0);
  ff.play(0, 1, 0);
  ff.play(1, 1, 0);
  CHECK(ff.current(1).strong == 0xFFFF);
  CHECK(ff.current(1).weak == 0x2000);
  CHECK(ff.activeCount(1) == 2);
  ff.setGain(0x8000);
  CHECK(ff.current(1).weak == static_cast<uint16_t>(0x1000u * 0x8000u / 0xFFFFu * 2));
  ff.erase(0);
  ff.setGain(0xFFFF);
  CHECK(ff.current(1).strong == 0xC000);
}

TEST_CASE("periodic effects drive both motors like ff-memless") {
  FfTracker ff;
  FfEffectParams p;
  p.kind = FfEffectParams::Kind::Periodic;
  p.periodicMagnitude = -0x4000;
  ff.upload(3, p, 0);
  ff.play(3, 1, 0);
  CHECK(ff.current(1).strong == 0x8000);
  CHECK(ff.current(1).weak == 0x8000);
}

TEST_CASE("re-upload of a playing effect updates it; bad ids are refused") {
  FfTracker ff;
  ff.upload(2, rumble(0x1000, 0), 0);
  ff.play(2, 1, 0);
  ff.upload(2, rumble(0x7000, 0x100), 10);
  CHECK(ff.current(20).strong == 0x7000);
  CHECK_FALSE(ff.upload(-1, rumble(1, 1), 0));
  CHECK_FALSE(ff.upload(FfTracker::kMaxEffects, rumble(1, 1), 0));
  ff.play(9, 1, 0);  // never uploaded: ignored
  CHECK(ff.activeCount(20) == 1);
  ff.stopAll();
  CHECK(ff.activeCount(20) == 0);
}
