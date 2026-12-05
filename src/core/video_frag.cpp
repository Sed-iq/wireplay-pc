#include "core/video_frag.h"

#include <cstring>

namespace wp::proto {

size_t buildVideoFragment(uint32_t session, uint32_t seq, uint32_t frameId, uint16_t width,
                          uint16_t height, const uint8_t* frame, size_t frameSize, uint16_t index,
                          uint8_t* out, size_t cap) {
  if (frameSize == 0 || frameSize > 0xFFFFFFFFull) return 0;
  const size_t count = (frameSize + kMaxFragPayload - 1) / kMaxFragPayload;
  if (count > 0xFFFF || index >= count) return 0;
  VideoFragment f;
  f.session = session;
  f.seq = seq;
  f.frame_id = frameId;
  f.frame_size = static_cast<uint32_t>(frameSize);
  f.frag_index = index;
  f.frag_count = static_cast<uint16_t>(count);
  f.codec = static_cast<uint8_t>(VideoCodec::Jpeg);
  f.flags = 1;
  f.width = width;
  f.height = height;
  const size_t off = static_cast<size_t>(index) * kMaxFragPayload;
  f.payload_len = static_cast<uint16_t>(
      (index + 1u == count) ? frameSize - off : kMaxFragPayload);
  f.payload = frame + off;
  return encodeVideoFragment(f, out, cap);
}

void Reassembler::reset() {
  partial_.clear();
  haveShown_ = false;
  lastShown_ = 0;
  stats_ = ReassemblerStats{};
}

void Reassembler::dropOlderThan(uint32_t frameId) {
  for (auto it = partial_.begin(); it != partial_.end();) {
    if (static_cast<int32_t>(it->first - frameId) < 0) {
      ++stats_.droppedIncomplete;
      it = partial_.erase(it);
    } else {
      ++it;
    }
  }
}

void Reassembler::expire(int64_t nowMs) {
  for (auto it = partial_.begin(); it != partial_.end();) {
    if (nowMs - it->second.firstMs > maxAgeMs_) {
      ++stats_.droppedIncomplete;
      it = partial_.erase(it);
    } else {
      ++it;
    }
  }
}

bool Reassembler::push(const VideoFragment& f, int64_t nowMs, CompletedFrame& out) {
  ++stats_.fragments;
  if (f.frag_count == 0 || f.frag_index >= f.frag_count || f.frame_size == 0) {
    ++stats_.invalid;
    return false;
  }
  if (haveShown_ && static_cast<int32_t>(f.frame_id - lastShown_) <= 0) {
    ++stats_.lateFragments;
    return false;
  }
  expire(nowMs);

  auto it = partial_.find(f.frame_id);
  if (it == partial_.end()) {
    Partial p;
    p.frameSize = f.frame_size;
    p.count = f.frag_count;
    p.width = f.width;
    p.height = f.height;
    p.codec = f.codec;
    p.firstMs = nowMs;
    p.data.resize(f.frame_size);
    p.got.assign(f.frag_count, 0);
    it = partial_.emplace(f.frame_id, std::move(p)).first;
    // Bound memory if a sender floods us with distinct frame ids.
    while (partial_.size() > 16) {
      ++stats_.droppedIncomplete;
      partial_.erase(partial_.begin() == it ? std::next(partial_.begin()) : partial_.begin());
    }
  }
  Partial& p = it->second;
  if (p.frameSize != f.frame_size || p.count != f.frag_count) {
    ++stats_.invalid;
    return false;
  }
  if (p.got[f.frag_index]) {
    ++stats_.duplicates;
    return false;
  }
  const size_t off = static_cast<size_t>(f.frag_index) * kMaxFragPayload;
  if (off + f.payload_len > p.data.size()) {
    ++stats_.invalid;
    return false;
  }
  std::memcpy(p.data.data() + off, f.payload, f.payload_len);
  p.got[f.frag_index] = 1;
  ++p.received;
  if (p.received < p.count) return false;

  out.frameId = f.frame_id;
  out.width = p.width;
  out.height = p.height;
  out.codec = p.codec;
  out.data = std::move(p.data);
  partial_.erase(it);
  haveShown_ = true;
  lastShown_ = out.frameId;
  ++stats_.completed;
  dropOlderThan(out.frameId);
  return true;
}

}  // namespace wp::proto
