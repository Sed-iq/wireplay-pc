#include "core/ff_tracker.h"

#include <algorithm>
#include <cstdlib>

namespace wp {

bool FfTracker::upload(int id, const FfEffectParams& params, int64_t nowMs) {
  if (id < 0 || id >= kMaxEffects) return false;
  Slot& s = slots_[static_cast<size_t>(id)];
  const bool wasPlaying = s.used && s.playing;
  s.used = true;
  s.p = params;
  if (wasPlaying) {
    // Updating a playing effect keeps it playing; restart the timing like
    // ff-memless does when an effect is re-uploaded.
    s.startMs = nowMs + params.delayMs;
    s.endMs = params.lengthMs ? s.startMs + params.lengthMs : -1;
  } else {
    s.playing = false;
  }
  return true;
}

void FfTracker::erase(int id) {
  if (id < 0 || id >= kMaxEffects) return;
  slots_[static_cast<size_t>(id)] = Slot{};
}

void FfTracker::play(int id, int count, int64_t nowMs) {
  if (id < 0 || id >= kMaxEffects) return;
  Slot& s = slots_[static_cast<size_t>(id)];
  if (!s.used) return;
  if (count <= 0) {
    s.playing = false;
    return;
  }
  s.playing = true;
  s.startMs = nowMs + s.p.delayMs;
  if (s.p.lengthMs == 0) {
    s.endMs = -1;
  } else {
    // Each repetition is delay + length; the motor is silent during delays
    // after the first, which ff-memless approximates the same way.
    const int64_t period = static_cast<int64_t>(s.p.lengthMs) + s.p.delayMs;
    s.endMs = nowMs + s.p.delayMs + s.p.lengthMs + period * (count - 1);
  }
}

void FfTracker::stopAll() {
  for (auto& s : slots_) s.playing = false;
}

bool FfTracker::audible(const Slot& s, int64_t nowMs) const {
  if (!s.used || !s.playing) return false;
  if (nowMs < s.startMs) return false;
  if (s.endMs >= 0 && nowMs >= s.endMs) return false;
  return true;
}

FfTracker::Output FfTracker::current(int64_t nowMs) const {
  uint32_t strong = 0, weak = 0;
  for (const Slot& s : slots_) {
    if (!audible(s, nowMs)) continue;
    switch (s.p.kind) {
      case FfEffectParams::Kind::Rumble:
        strong += static_cast<uint32_t>(s.p.strong) * gain_ / 0xFFFFu;
        weak += static_cast<uint32_t>(s.p.weak) * gain_ / 0xFFFFu;
        break;
      case FfEffectParams::Kind::Periodic: {
        // ff-memless: |magnitude| scaled 0x7fff -> 0xffff, applied to both.
        uint32_t m = static_cast<uint32_t>(std::abs(static_cast<int>(s.p.periodicMagnitude)));
        m = std::min<uint32_t>(m * 2u, 0xFFFFu);
        m = m * gain_ / 0xFFFFu;
        strong += m;
        weak += m;
        break;
      }
      case FfEffectParams::Kind::Other:
        break;
    }
  }
  Output o;
  o.strong = static_cast<uint16_t>(std::min<uint32_t>(strong, 0xFFFFu));
  o.weak = static_cast<uint16_t>(std::min<uint32_t>(weak, 0xFFFFu));
  return o;
}

int64_t FfTracker::nextChangeMs(int64_t nowMs) const {
  int64_t next = -1;
  for (const Slot& s : slots_) {
    if (!s.used || !s.playing) continue;
    int64_t t = -1;
    if (nowMs < s.startMs)
      t = s.startMs;
    else if (s.endMs >= 0 && nowMs < s.endMs)
      t = s.endMs;
    if (t >= 0 && (next < 0 || t < next)) next = t;
  }
  return next;
}

int FfTracker::activeCount(int64_t nowMs) const {
  int n = 0;
  for (const Slot& s : slots_)
    if (audible(s, nowMs)) ++n;
  return n;
}

}  // namespace wp
