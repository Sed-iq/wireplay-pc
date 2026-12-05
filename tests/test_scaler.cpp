// Scaler sanity.
#include <doctest/doctest.h>

#include <cstdlib>
#include <vector>

#include "core/scaler.h"
#include "server/video_streamer.h"

using wp::fitInside;

TEST_CASE("fitInside keeps aspect, never upscales") {
  int w, h;
  fitInside(1920, 1080, 960, 540, w, h);
  CHECK(w == 960);
  CHECK(h == 540);
  fitInside(1920, 1080, 1280, 720, w, h);
  CHECK(w == 1280);
  CHECK(h == 720);
  fitInside(1366, 768, 960, 540, w, h);
  CHECK(w == 960);
  CHECK(h == 540);
  fitInside(800, 600, 1280, 720, w, h);  // smaller than the box: unchanged
  CHECK(w == 800);
  CHECK(h == 600);
  fitInside(2560, 1600, 960, 540, w, h);  // 16:10 into 16:9: height-bound
  CHECK(h == 540);
  CHECK(w == 864);
  fitInside(1080, 1920, 960, 540, w, h);  // portrait
  CHECK(h == 540);
  CHECK(std::abs(w - 304) <= 1);
  fitInside(3840, 2160, 0, 0, w, h);  // no limit
  CHECK(w == 3840);
}

TEST_CASE("uniform colour stays uniform at every scale") {
  const int sw = 1366, sh = 768;
  std::vector<uint8_t> src(sw * sh * 4);
  for (size_t i = 0; i < src.size(); i += 4) {
    src[i] = 10;
    src[i + 1] = 120;
    src[i + 2] = 250;
    src[i + 3] = 0;
  }
  wp::Scaler s;
  for (auto dims : {std::pair<int, int>{960, 540}, {640, 360}, {1280, 720}, {300, 169}, {683, 384}}) {
    const int dw = dims.first, dh = dims.second;
    std::vector<uint8_t> dst(dw * dh * 4, 0);
    s.scaleBGRX(src.data(), sw, sh, sw * 4, dst.data(), dw, dh, dw * 4);
    bool ok = true;
    for (size_t i = 0; i < dst.size(); i += 4)
      ok = ok && dst[i] == 10 && dst[i + 1] == 120 && dst[i + 2] == 250;
    CAPTURE(dw);
    CHECK(ok);
  }
}

TEST_CASE("2x box filter averages exactly") {
  // 4x2 source -> 2x1.
  const uint8_t src[4 * 2 * 4] = {
      0,   0,   0,   0, 100, 100, 100, 0, 10, 20, 30, 0, 10, 20, 30, 0,
      200, 200, 200, 0, 100, 100, 100, 0, 10, 20, 30, 0, 50, 60, 70, 0,
  };
  uint8_t dst[2 * 4];
  wp::boxDownscaleBGRX(src, 4, 2, 16, 2, dst, 8);
  CHECK(dst[0] == 100);
  CHECK(dst[1] == 100);
  CHECK(dst[4] == 20);
  CHECK(dst[5] == 30);
  CHECK(dst[6] == 40);
}

TEST_CASE("horizontal gradient stays monotonic after downscale") {
  const int sw = 1920, sh = 1080, dw = 1280, dh = 720;
  std::vector<uint8_t> src(sw * sh * 4);
  for (int y = 0; y < sh; ++y)
    for (int x = 0; x < sw; ++x) {
      uint8_t* p = &src[(y * sw + x) * 4];
      p[0] = p[1] = p[2] = static_cast<uint8_t>(x * 255 / (sw - 1));
    }
  std::vector<uint8_t> dst(dw * dh * 4);
  wp::Scaler s;
  s.scaleBGRX(src.data(), sw, sh, sw * 4, dst.data(), dw, dh, dw * 4);
  bool mono = true;
  for (int x = 1; x < dw; ++x) mono = mono && dst[(dh / 2 * dw + x) * 4] >= dst[(dh / 2 * dw + x - 1) * 4];
  CHECK(mono);
  CHECK(dst[(dh / 2 * dw) * 4] <= 2);
  CHECK(dst[(dh / 2 * dw + dw - 1) * 4] >= 253);
}

TEST_CASE("video output size follows the phone's request") {
  wp::VideoParams p;
  p.maxW = 1280;
  p.maxH = 720;
  int w, h;
  wp::VideoStreamer::outputSize(1366, 768, p, w, h);
  CHECK(w == 1280);
  CHECK(h == 720);
  p.maxW = 4000;
  p.maxH = 4000;
  wp::VideoStreamer::outputSize(1366, 768, p, w, h);
  CHECK(w == 1366);
  CHECK(h == 768);
}
