// wireplay-bench: measures the video sync pipeline (capture, scale, JPEG
// encode) on this machine, at the protocol's preset sizes.
//
//   wireplay-bench [--frames N] [--synthetic] [--monitor I] [--save-dir DIR]
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "core/clock.h"
#include "core/jpeg.h"
#include "core/scaler.h"
#include "platform/platform.h"
#include "platform/screen_capture.h"

using namespace wp;

namespace {

struct Timing {
  std::vector<double> v;
  void add(double x) { v.push_back(x); }
  double avg() const {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0 : s / v.size();
  }
  double pct(double p) const {
    if (v.empty()) return 0;
    std::vector<double> c = v;
    std::sort(c.begin(), c.end());
    return c[std::min(c.size() - 1, static_cast<size_t>(p * c.size()))];
  }
};

// A desktop-like synthetic test image: gradients, text-like stripes, noise.
std::vector<uint8_t> synthetic(int w, int h) {
  std::vector<uint8_t> img(static_cast<size_t>(w) * h * 4);
  uint32_t seed = 12345;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      uint8_t* p = &img[(static_cast<size_t>(y) * w + x) * 4];
      seed = seed * 1103515245u + 12345u;
      const int n = (seed >> 24) & 15;
      const bool text = ((y / 14) % 3 == 0) && ((x / 3) % 4 != 0) && x > w / 3;
      p[0] = static_cast<uint8_t>(text ? 30 : (x * 255 / w + n) & 255);
      p[1] = static_cast<uint8_t>(text ? 30 : (y * 255 / h) & 255);
      p[2] = static_cast<uint8_t>(text ? 30 : 128 + 100 * std::sin(x * 0.01 + y * 0.02));
      p[3] = 255;
    }
  }
  return img;
}

}  // namespace

int main(int argc, char** argv) {
  platformEarlyInit();
  int frames = 60;
  bool forceSynthetic = false;
  int monitor = 0;
  std::string saveDir;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) frames = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--synthetic")) forceSynthetic = true;
    else if (!std::strcmp(argv[i], "--monitor") && i + 1 < argc) monitor = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--save-dir") && i + 1 < argc) saveDir = argv[++i];
  }

  std::unique_ptr<IScreenCapture> cap;
  FrameView frame;
  std::vector<uint8_t> synth;
  Timing capT;
  std::string why;
  DisplayLayout layout;
  bool live = false;
  if (!forceSynthetic && screenCaptureSupported(&why) && queryDisplayLayout(layout, &why) &&
      !layout.monitors.empty()) {
    const MonitorInfo& m = layout.monitors[std::min<size_t>(monitor, layout.monitors.size() - 1)];
    cap = createScreenCapture();
    if (cap->open(m, &why)) {
      live = true;
      std::printf("Capture: %s, monitor %s %dx%d\n", cap->name(), m.name.c_str(), m.rect.w, m.rect.h);
      for (int i = 0; i < frames; ++i) {
        const int64_t t0 = nowUs();
        if (!cap->grab(frame, 20, &why)) {
          std::printf("grab failed: %s\n", why.c_str());
          live = false;
          break;
        }
        capT.add((nowUs() - t0) / 1000.0);
      }
    }
  }
  if (!live) {
    std::printf("Using a synthetic 1920x1080 image (%s)\n", why.c_str());
    synth = synthetic(1920, 1080);
    frame.data = synth.data();
    frame.width = 1920;
    frame.height = 1080;
    frame.stride = 1920 * 4;
  } else {
    std::printf("capture: avg %.2f ms  p95 %.2f ms\n", capT.avg(), capT.pct(0.95));
  }
  // Copy the frame so every run encodes the same picture.
  std::vector<uint8_t> src(static_cast<size_t>(frame.stride) * frame.height);
  std::memcpy(src.data(), frame.data, src.size());
  if (cap) cap->close();

  std::printf("JPEG encoder: %s\n\n", JpegEncoder::backendName().c_str());
  std::printf("%-22s %-9s %9s %9s %9s %9s %10s\n", "preset", "dct", "scale ms", "enc ms", "enc p95",
              "total ms", "KB/frame");
  struct Preset {
    const char* name;
    int w, h, q;
  } presets[] = {{"low 640x360 q60", 640, 360, 60},
                 {"balanced 960x540 q65", 960, 540, 65},
                 {"high 1280x720 q70", 1280, 720, 70}};
  JpegEncoder enc;
  Scaler scaler;
  for (const auto& p : presets) {
    int ow, oh;
    fitInside(frame.width, frame.height, p.w, p.h, ow, oh);
    std::vector<uint8_t> scaled(static_cast<size_t>(ow) * oh * 4);
    for (int fast = 0; fast < 2; ++fast) {
      enc.setFastDct(fast != 0);
      Timing sc, en;
      std::vector<uint8_t> out;
      for (int i = 0; i < frames; ++i) {
        const int64_t t0 = nowUs();
        scaler.scaleBGRX(src.data(), frame.width, frame.height, frame.stride, scaled.data(), ow, oh,
                         ow * 4);
        const int64_t t1 = nowUs();
        enc.encodeBGRX(scaled.data(), ow, oh, ow * 4, p.q, out);
        const int64_t t2 = nowUs();
        sc.add((t1 - t0) / 1000.0);
        en.add((t2 - t1) / 1000.0);
      }
      char label[64];
      std::snprintf(label, sizeof(label), "%dx%d q%d", ow, oh, p.q);
      std::printf("%-22s %-9s %9.2f %9.2f %9.2f %9.2f %10.1f\n", label, fast ? "ifast" : "islow",
                  sc.avg(), en.avg(), en.pct(0.95), sc.avg() + en.avg(), out.size() / 1024.0);
      if (!saveDir.empty() && !fast) {
        const std::string path = saveDir + "/bench_" + std::to_string(ow) + "x" + std::to_string(oh) + ".jpg";
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
      }
    }
  }
  return 0;
}
