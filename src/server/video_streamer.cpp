#include "server/video_streamer.h"

#include <algorithm>
#include <chrono>

#include "core/clock.h"
#include "core/jpeg.h"
#include "core/log.h"
#include "core/protocol.h"
#include "core/scaler.h"
#include "core/video_frag.h"

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#endif

namespace wp {

namespace {

constexpr int kBurstFragments = 8;

void sleepUs(int64_t us) {
  if (us > 0) std::this_thread::sleep_for(std::chrono::microseconds(us));
}

double ema(double prev, double v, double a = 0.1) { return prev == 0 ? v : prev + a * (v - prev); }

}  // namespace

VideoStreamer::VideoStreamer(net::SocketHandle udp) : udp_(udp) {
  stats_.encoder = JpegEncoder::backendName();
}

VideoStreamer::~VideoStreamer() { stopThreads(); }

void VideoStreamer::outputSize(int srcW, int srcH, const VideoParams& p, int& w, int& h) {
  fitInside(srcW, srcH, p.maxW, p.maxH, w, h);
}

int VideoStreamer::effectiveFps(const VideoParams& p) const {
  return std::max(1, std::min(p.fps, maxFps_));
}

bool VideoStreamer::currentMonitor(MonitorInfo& out, std::string* why) {
  DisplayLayout layout;
  if (!queryDisplayLayout(layout, why) || layout.monitors.empty()) return false;
  int idx = 0;
  {
    std::lock_guard<std::mutex> lk(mu_);
    idx = monitorIndex_;
  }
  if (idx < 0 || idx >= static_cast<int>(layout.monitors.size())) idx = 0;
  out = layout.monitors[static_cast<size_t>(idx)];
  return true;
}

VideoOutputInfo VideoStreamer::subscribe(uint32_t session, const VideoParams& params) {
  VideoOutputInfo info;
  std::string why;
  if (!screenCaptureSupported(&why)) {
    info.reason = why;
    return info;
  }
  MonitorInfo mon;
  if (!currentMonitor(mon, &why)) {
    info.reason = why.empty() ? "no monitor to capture" : why;
    return info;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    Subscriber& s = subs_[session];
    const bool fresh = s.session == 0;
    s.session = session;
    s.params = params;
    if (fresh) s.nextDueUs = 0;
    outputSize(mon.rect.w, mon.rect.h, params, s.outW, s.outH);
    info.active = true;
    info.width = s.outW;
    info.height = s.outH;
    info.fps = effectiveFps(params);
  }
  ensureThreads();
  captureCv_.notify_all();
  return info;
}

void VideoStreamer::unsubscribe(uint32_t session) {
  bool empty;
  {
    std::lock_guard<std::mutex> lk(mu_);
    subs_.erase(session);
    empty = subs_.empty();
  }
  {
    std::lock_guard<std::mutex> lk(sendMu_);
    pendingJobs_.erase(session);
  }
  if (empty) stopThreads();
}

void VideoStreamer::unsubscribeAll() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    subs_.clear();
  }
  {
    std::lock_guard<std::mutex> lk(sendMu_);
    pendingJobs_.clear();
  }
  stopThreads();
}

void VideoStreamer::setEndpoint(uint32_t session, const net::Endpoint& ep) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = subs_.find(session);
  if (it == subs_.end()) return;
  if (!it->second.epKnown || it->second.ep != ep) {
    it->second.ep = ep;
    it->second.epKnown = true;
    captureCv_.notify_all();
  }
}

bool VideoStreamer::isSubscribed(uint32_t session) const {
  std::lock_guard<std::mutex> lk(mu_);
  return subs_.count(session) != 0;
}

void VideoStreamer::setMonitor(int index) {
  std::lock_guard<std::mutex> lk(mu_);
  if (monitorIndex_ != index) {
    monitorIndex_ = index;
    reopen_ = true;
  }
}

void VideoStreamer::setMaxFps(int fps) {
  std::lock_guard<std::mutex> lk(mu_);
  maxFps_ = std::max(1, std::min(fps, 120));
}

void VideoStreamer::setDrawCursor(bool on) {
  std::lock_guard<std::mutex> lk(mu_);
  drawCursor_ = on;
}

VideoStats VideoStreamer::stats() const {
  VideoStats s;
  {
    std::lock_guard<std::mutex> lk(statsMu_);
    s = stats_;
  }
  std::lock_guard<std::mutex> lk(mu_);
  s.subscribers = static_cast<int>(subs_.size());
  return s;
}

void VideoStreamer::ensureThreads() {
  if (captureThread_.joinable()) return;
  stop_ = false;
#ifdef _WIN32
  timeBeginPeriod(1);  // 1 ms sleep granularity for pacing
#endif
  {
    std::lock_guard<std::mutex> lk(statsMu_);
    stats_.running = true;
    stats_.error.clear();
  }
  captureThread_ = std::thread([this] { captureLoop(); });
  senderThread_ = std::thread([this] { senderLoop(); });
}

void VideoStreamer::stopThreads() {
  if (!captureThread_.joinable()) return;
  stop_ = true;
  captureCv_.notify_all();
  sendCv_.notify_all();
  captureThread_.join();
  senderThread_.join();
#ifdef _WIN32
  timeEndPeriod(1);
#endif
  std::lock_guard<std::mutex> lk(statsMu_);
  stats_.running = false;
  stats_.fps = 0;
  stats_.mbitPerSec = 0;
}

void VideoStreamer::captureLoop() {
  std::unique_ptr<IScreenCapture> cap = createScreenCapture();
  bool opened = false;
  MonitorInfo mon;
  JpegEncoder encoder;
  Scaler scaler;
  std::vector<uint8_t> scaled;
  int64_t lastLayoutCheckUs = 0;
  int64_t retryAtUs = 0;
  int64_t fpsWindowStart = nowUs();
  int fpsFrames = 0;
  uint64_t fpsBytes = 0;
  std::map<uint32_t, int64_t> lastSentUs;

  while (!stop_) {
    // Wait until a subscriber with a known endpoint is due.
    int64_t dueUs = 0;
    bool drawCursor = true, reopen = false;
    {
      std::unique_lock<std::mutex> lk(mu_);
      captureCv_.wait_for(lk, std::chrono::milliseconds(100), [&] {
        if (stop_) return true;
        for (auto& kv : subs_)
          if (kv.second.epKnown) return true;
        return false;
      });
      if (stop_) break;
      bool any = false;
      for (auto& kv : subs_) {
        if (!kv.second.epKnown) continue;
        if (!any || kv.second.nextDueUs < dueUs) dueUs = kv.second.nextDueUs;
        any = true;
      }
      if (!any) continue;
      drawCursor = drawCursor_;
      reopen = reopen_;
      reopen_ = false;
      const int64_t now = nowUs();
      if (dueUs > now) {
        captureCv_.wait_for(lk, std::chrono::microseconds(dueUs - now), [&] { return stop_.load(); });
        if (stop_) break;
        continue;  // re-evaluate (subscribers may have changed)
      }
    }

    int64_t now = nowUs();
    // (Re)open the capture when needed, and re-check the layout every 2 s.
    if (opened && now - lastLayoutCheckUs > 2000000) {
      lastLayoutCheckUs = now;
      MonitorInfo m;
      if (currentMonitor(m, nullptr) && (m.rect != mon.rect || m.name != mon.name)) reopen = true;
    }
    if (reopen && opened) {
      cap->close();
      opened = false;
    }
    if (!opened) {
      if (now < retryAtUs) {
        sleepUs(std::min<int64_t>(retryAtUs - now, 100000));
        continue;
      }
      std::string err;
      if (!currentMonitor(mon, &err) || !cap->open(mon, &err)) {
        WP_WARN("Video capture unavailable: %s", err.c_str());
        {
          std::lock_guard<std::mutex> lk(statsMu_);
          stats_.error = err;
        }
        retryAtUs = now + 1000000;
        continue;
      }
      opened = true;
      lastLayoutCheckUs = now;
      WP_INFO("Video capture: %s on %s (%dx%d at %d,%d)", cap->name(), mon.name.c_str(), mon.rect.w,
              mon.rect.h, mon.rect.x, mon.rect.y);
      std::lock_guard<std::mutex> lk(statsMu_);
      stats_.backend = cap->name();
      stats_.error.clear();
    }
    cap->setDrawCursor(drawCursor);

    const int64_t t0 = nowUs();
    FrameView frame;
    std::string err;
    if (!cap->grab(frame, 20, &err)) {
      WP_WARN("Video capture failed: %s", err.c_str());
      cap->close();
      opened = false;
      retryAtUs = nowUs() + 200000;
      continue;
    }
    const int64_t t1 = nowUs();

    // Collect due subscribers and group them by output format.
    struct Target {
      uint32_t session;
      int w, h, q;
    };
    std::vector<Target> targets;
    std::vector<std::pair<uint32_t, VideoOutputInfo>> changed;
    now = nowUs();
    {
      std::lock_guard<std::mutex> lk(mu_);
      for (auto& kv : subs_) {
        Subscriber& s = kv.second;
        if (!s.epKnown || s.nextDueUs > now + 1000) continue;
        const int fps = effectiveFps(s.params);
        const int64_t interval = 1000000 / fps;
        s.nextDueUs = (s.nextDueUs == 0 || now - s.nextDueUs > interval) ? now + interval
                                                                         : s.nextDueUs + interval;
        // A static screen (backend says unchanged) is refreshed at 2 fps.
        if (frame.unchanged) {
          auto it = lastSentUs.find(s.session);
          if (it != lastSentUs.end() && now - it->second < 500000) continue;
        }
        int w, h;
        outputSize(frame.width, frame.height, s.params, w, h);
        if (w != s.outW || h != s.outH) {
          s.outW = w;
          s.outH = h;
          VideoOutputInfo info;
          info.active = true;
          info.width = w;
          info.height = h;
          info.fps = fps;
          changed.emplace_back(s.session, info);
        }
        targets.push_back(Target{s.session, w, h, s.params.quality});
      }
    }
    for (auto& c : changed)
      if (onInfoChanged) onInfoChanged(c.first, c.second);

    double scaleMs = 0, encodeMs = 0;
    int encodes = 0;
    std::vector<bool> done(targets.size(), false);
    for (size_t i = 0; i < targets.size(); ++i) {
      if (done[i]) continue;
      const Target& t = targets[i];
      const int64_t s0 = nowUs();
      const uint8_t* src = frame.data;
      int stride = frame.stride;
      if (t.w != frame.width || t.h != frame.height) {
        scaled.resize(static_cast<size_t>(t.w) * t.h * 4);
        scaler.scaleBGRX(frame.data, frame.width, frame.height, frame.stride, scaled.data(), t.w,
                         t.h, t.w * 4);
        src = scaled.data();
        stride = t.w * 4;
      }
      const int64_t s1 = nowUs();
      auto enc = std::make_shared<EncodedFrame>();
      enc->width = t.w;
      enc->height = t.h;
      if (!encoder.encodeBGRX(src, t.w, t.h, stride, t.q, enc->jpeg)) {
        WP_WARN("JPEG encode failed");
        continue;
      }
      const int64_t s2 = nowUs();
      scaleMs += (s1 - s0) / 1000.0;
      encodeMs += (s2 - s1) / 1000.0;
      ++encodes;
      std::shared_ptr<const EncodedFrame> shared = enc;
      for (size_t j = i; j < targets.size(); ++j) {
        if (done[j] || targets[j].w != t.w || targets[j].h != t.h || targets[j].q != t.q) continue;
        done[j] = true;
        lastSentUs[targets[j].session] = now;
        std::lock_guard<std::mutex> lk(sendMu_);
        auto& slot = pendingJobs_[targets[j].session];
        if (slot.frame) {
          std::lock_guard<std::mutex> sl(statsMu_);
          ++stats_.framesDropped;  // the sender didn't get to the previous one
        }
        slot.frame = shared;
        slot.session = targets[j].session;
        ++fpsFrames;
        fpsBytes += shared->jpeg.size();
      }
      sendCv_.notify_one();
    }

    {
      std::lock_guard<std::mutex> lk(statsMu_);
      stats_.captureW = frame.width;
      stats_.captureH = frame.height;
      stats_.captureMs = ema(stats_.captureMs, (t1 - t0) / 1000.0);
      if (encodes) {
        stats_.scaleMs = ema(stats_.scaleMs, scaleMs / encodes);
        stats_.encodeMs = ema(stats_.encodeMs, encodeMs / encodes);
      }
      const int64_t tw = nowUs() - fpsWindowStart;
      if (tw >= 1000000) {
        stats_.fps = fpsFrames * 1e6 / tw;
        stats_.kbPerFrame = fpsFrames ? (fpsBytes / 1024.0) / fpsFrames : 0;
        stats_.mbitPerSec = fpsBytes * 8.0 / tw;
        fpsWindowStart = nowUs();
        fpsFrames = 0;
        fpsBytes = 0;
      }
    }
  }
  cap->close();
}

void VideoStreamer::senderLoop() {
  std::vector<uint8_t> pkt(proto::kMaxVideoPacket);
  while (!stop_) {
    SendJob job;
    {
      std::unique_lock<std::mutex> lk(sendMu_);
      sendCv_.wait_for(lk, std::chrono::milliseconds(100),
                       [&] { return stop_ || !pendingJobs_.empty(); });
      if (stop_) break;
      if (pendingJobs_.empty()) continue;
      auto it = pendingJobs_.begin();
      job = it->second;
      pendingJobs_.erase(it);
    }
    if (!job.frame) continue;

    net::Endpoint ep;
    uint32_t seq = 0, frameId = 0;
    int fps = 30;
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = subs_.find(job.session);
      if (it == subs_.end() || !it->second.epKnown) continue;
      ep = it->second.ep;
      seq = it->second.seq;
      frameId = it->second.frameId++;
      fps = effectiveFps(it->second.params);
    }
    const EncodedFrame& f = *job.frame;
    const uint16_t count = proto::fragmentCount(f.jpeg.size());
    // Spread the fragments over ~60% of the frame interval in small bursts.
    const int bursts = (count + kBurstFragments - 1) / kBurstFragments;
    const int64_t budgetUs = static_cast<int64_t>(600000.0 / fps);
    const int64_t gapUs = bursts > 1 ? std::min<int64_t>(budgetUs / bursts, 4000) : 0;
    bool aborted = false;
    for (uint16_t i = 0; i < count && !stop_ && !aborted; ++i) {
      const size_t n = proto::buildVideoFragment(job.session, seq, frameId,
                                                 static_cast<uint16_t>(f.width),
                                                 static_cast<uint16_t>(f.height), f.jpeg.data(),
                                                 f.jpeg.size(), i, pkt.data(), pkt.size());
      if (!n) {
        aborted = true;
        break;
      }
      int tries = 0;
      while (net::sendToHandle(udp_, pkt.data(), n, ep) < 0) {
        const int e = net::lastError();
        if (!net::isWouldBlock(e) || ++tries > 5) {
          aborted = true;  // drop the rest of the frame
          break;
        }
        sleepUs(1000);
      }
      ++seq;
      if ((i + 1) % kBurstFragments == 0 && i + 1 < count && gapUs >= 300) sleepUs(gapUs);
    }
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = subs_.find(job.session);
      if (it != subs_.end()) it->second.seq = seq;
    }
    std::lock_guard<std::mutex> lk(statsMu_);
    if (aborted)
      ++stats_.framesDropped;
    else
      ++stats_.framesSent;
  }
}

}  // namespace wp
