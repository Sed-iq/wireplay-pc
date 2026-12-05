// Fragmenter <-> reassembler, including loss, reordering and duplicates.
#include <doctest/doctest.h>

#include <algorithm>
#include <random>

#include "core/jpeg.h"
#include "core/video_frag.h"

using namespace wp::proto;

namespace {

std::vector<uint8_t> makeFrame(size_t size, uint8_t seed) {
  std::vector<uint8_t> f(size);
  for (size_t i = 0; i < size; ++i) f[i] = static_cast<uint8_t>(i * 31 + seed);
  return f;
}

std::vector<std::vector<uint8_t>> fragment(uint32_t frameId, const std::vector<uint8_t>& frame,
                                           uint32_t& seq) {
  std::vector<std::vector<uint8_t>> out;
  const uint16_t count = fragmentCount(frame.size());
  for (uint16_t i = 0; i < count; ++i) {
    std::vector<uint8_t> pkt(kMaxVideoPacket);
    const size_t n =
        buildVideoFragment(7, seq++, frameId, 960, 540, frame.data(), frame.size(), i, pkt.data(), pkt.size());
    REQUIRE(n > 0);
    pkt.resize(n);
    out.push_back(pkt);
  }
  return out;
}

bool feed(Reassembler& r, const std::vector<uint8_t>& pkt, int64_t now, CompletedFrame& out) {
  VideoFragment f;
  REQUIRE(decodeVideoFragment(pkt.data(), pkt.size(), f));
  return r.push(f, now, out);
}

}  // namespace

TEST_CASE("fragment sizes follow MAX_FRAG_PAYLOAD") {
  CHECK(fragmentCount(1) == 1);
  CHECK(fragmentCount(1200) == 1);
  CHECK(fragmentCount(1201) == 2);
  CHECK(fragmentCount(2500) == 3);
  uint32_t seq = 0;
  auto frags = fragment(1, makeFrame(2500, 1), seq);
  REQUIRE(frags.size() == 3);
  CHECK(frags[0].size() == kVideoHeaderSize + 1200);
  CHECK(frags[1].size() == kVideoHeaderSize + 1200);
  CHECK(frags[2].size() == kVideoHeaderSize + 100);
  CHECK(seq == 3);
}

TEST_CASE("round trip in order, shuffled, and with duplicates") {
  std::mt19937 rng(42);
  uint32_t seq = 0;
  Reassembler r;
  for (uint32_t id = 1; id <= 20; ++id) {
    const auto frame = makeFrame(1000 + id * 977, static_cast<uint8_t>(id));
    auto frags = fragment(id, frame, seq);
    if (id % 2 == 0) std::shuffle(frags.begin(), frags.end(), rng);
    if (id % 3 == 0) frags.push_back(frags[0]);  // duplicate after completion
    if (id % 5 == 0) frags.insert(frags.begin() + 1, frags[0]);  // duplicate before
    int completed = 0;
    for (const auto& p : frags) {
      CompletedFrame out;
      if (feed(r, p, 1000 + id, out)) {
        ++completed;
        CHECK(out.frameId == id);
        CHECK(out.width == 960);
        CHECK(out.height == 540);
        CHECK(out.data == frame);
      }
    }
    CHECK(completed == 1);
  }
  CHECK(r.stats().completed == 20);
  CHECK(r.stats().duplicates >= 4);
}

TEST_CASE("lost fragments leave the frame incomplete, later frames still arrive") {
  uint32_t seq = 0;
  Reassembler r;
  CompletedFrame out;
  auto f1 = fragment(1, makeFrame(5000, 1), seq);
  auto f2 = fragment(2, makeFrame(5000, 2), seq);
  // Frame 1 loses fragment 2.
  for (size_t i = 0; i < f1.size(); ++i)
    if (i != 2) CHECK_FALSE(feed(r, f1[i], 0, out));
  CHECK(r.pending() == 1);
  bool done = false;
  for (const auto& p : f2) done = feed(r, p, 10, out) || done;
  CHECK(done);
  CHECK(out.frameId == 2);
  // Incomplete frame 1 is older than the newest complete frame: discarded.
  CHECK(r.pending() == 0);
  CHECK(r.stats().droppedIncomplete == 1);
  // The missing fragment arriving late is ignored.
  CHECK_FALSE(feed(r, f1[2], 20, out));
  CHECK(r.stats().lateFragments == 1);
}

TEST_CASE("interleaved frames and the 200 ms expiry") {
  uint32_t seq = 0;
  Reassembler r(200);
  CompletedFrame out;
  auto a = fragment(10, makeFrame(3000, 1), seq);
  auto b = fragment(11, makeFrame(3000, 2), seq);
  // Interleave a and b; b completes first because a's last piece is held.
  CHECK_FALSE(feed(r, a[0], 0, out));
  CHECK_FALSE(feed(r, b[0], 0, out));
  CHECK_FALSE(feed(r, a[1], 0, out));
  CHECK_FALSE(feed(r, b[1], 0, out));
  CHECK(feed(r, b[2], 0, out));
  CHECK(out.frameId == 11);
  // a[2] is now older than the shown frame.
  CHECK_FALSE(feed(r, a[2], 0, out));

  // A partial frame older than 200 ms is thrown away.
  auto c = fragment(12, makeFrame(3000, 3), seq);
  CHECK_FALSE(feed(r, c[0], 1000, out));
  CHECK(r.pending() == 1);
  r.expire(1300);
  CHECK(r.pending() == 0);
}

TEST_CASE("frame ids wrap around") {
  uint32_t seq = 0;
  Reassembler r;
  CompletedFrame out;
  for (uint32_t id : {0xFFFFFFFEu, 0xFFFFFFFFu, 0u, 1u}) {
    bool done = false;
    for (const auto& p : fragment(id, makeFrame(1500, 9), seq)) done = feed(r, p, 0, out) || done;
    CHECK(done);
    CHECK(out.frameId == id);
  }
  // An old frame id (before the wrap) is late.
  auto old = fragment(0xFFFFFFF0u, makeFrame(100, 1), seq);
  CHECK_FALSE(feed(r, old[0], 0, out));
}

TEST_CASE("JPEG encode produces a decodable image") {
  const int w = 64, h = 48;
  std::vector<uint8_t> bgrx(w * h * 4);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      uint8_t* p = &bgrx[(y * w + x) * 4];
      p[0] = 200;  // blue
      p[1] = static_cast<uint8_t>(x * 4);
      p[2] = 20;  // red
      p[3] = 0;
    }
  wp::JpegEncoder enc;
  std::vector<uint8_t> jpeg;
  REQUIRE(enc.encodeBGRX(bgrx.data(), w, h, w * 4, 80, jpeg));
  REQUIRE(jpeg.size() > 100);
  CHECK(jpeg[0] == 0xFF);
  CHECK(jpeg[1] == 0xD8);
  if (wp::jpegDecodeSupported()) {
    wp::DecodedImage img;
    REQUIRE(wp::decodeJpeg(jpeg.data(), jpeg.size(), img));
    CHECK(img.width == w);
    CHECK(img.height == h);
    // Channel order survived (BGRX in, RGB out): mostly blue, little red.
    const uint8_t* c = &img.rgb[(h / 2 * w + 1) * 3];
    CHECK(c[2] > 150);
    CHECK(c[0] < 70);
  }
  // Reusing the encoder works and output shrinks with quality.
  std::vector<uint8_t> low;
  REQUIRE(enc.encodeBGRX(bgrx.data(), w, h, w * 4, 10, low));
  CHECK(low.size() < jpeg.size());
}
