// Video sync: one capture/encode thread shared by all subscribers, plus a
// pacing sender thread. Frames are dropped, never queued, when behind.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "net/socket.h"
#include "platform/screen_capture.h"

namespace wp {

struct VideoParams {
  int maxW = 960, maxH = 540, fps = 30, quality = 65;
};

struct VideoOutputInfo {
  bool active = false;
  int width = 0, height = 0, fps = 0;
  std::string reason;  // when not active
};

struct VideoStats {
  bool running = false;
  std::string backend;     // capture backend name
  std::string encoder;     // jpeg backend name
  std::string error;       // last capture error
  int captureW = 0, captureH = 0;
  double fps = 0;          // frames sent per second (all subscribers)
  double kbPerFrame = 0;
  double captureMs = 0, scaleMs = 0, encodeMs = 0;  // smoothed per frame
  double mbitPerSec = 0;
  uint64_t framesSent = 0, framesDropped = 0;
  int subscribers = 0;
};

class VideoStreamer {
 public:
  // `udp` must stay valid while the streamer runs (sendto is thread-safe).
  explicit VideoStreamer(net::SocketHandle udp);
  ~VideoStreamer();

  // Called from the server IO thread.
  VideoOutputInfo subscribe(uint32_t session, const VideoParams& params);
  void unsubscribe(uint32_t session);
  void unsubscribeAll();
  void setEndpoint(uint32_t session, const net::Endpoint& ep);
  bool isSubscribed(uint32_t session) const;
  void setMonitor(int index);
  void setMaxFps(int fps);
  void setDrawCursor(bool on);
  VideoStats stats() const;

  // Invoked (from the capture thread) when a subscriber's output size changes
  // or the stream stops because capture failed.
  std::function<void(uint32_t session, const VideoOutputInfo&)> onInfoChanged;

  // Output size for a monitor and request (exposed for tests).
  static void outputSize(int srcW, int srcH, const VideoParams& p, int& w, int& h);

 private:
  struct Subscriber {
    uint32_t session = 0;
    VideoParams params;
    net::Endpoint ep;
    bool epKnown = false;
    int64_t nextDueUs = 0;
    uint32_t seq = 0;
    uint32_t frameId = 0;
    int outW = 0, outH = 0;
  };
  struct EncodedFrame {
    std::vector<uint8_t> jpeg;
    int width = 0, height = 0;
  };
  struct SendJob {
    std::shared_ptr<const EncodedFrame> frame;
    uint32_t session = 0;
  };

  void ensureThreads();
  void stopThreads();
  void captureLoop();
  void senderLoop();
  bool currentMonitor(MonitorInfo& out, std::string* why);
  int effectiveFps(const VideoParams& p) const;

  net::SocketHandle udp_;
  mutable std::mutex mu_;
  std::map<uint32_t, Subscriber> subs_;
  int monitorIndex_ = 0;
  int maxFps_ = 60;
  bool drawCursor_ = true;
  bool reopen_ = false;

  std::thread captureThread_, senderThread_;
  std::atomic<bool> stop_{false};
  std::condition_variable captureCv_;

  std::mutex sendMu_;
  std::condition_variable sendCv_;
  std::map<uint32_t, SendJob> pendingJobs_;  // latest frame per session

  mutable std::mutex statsMu_;
  VideoStats stats_;
};

}  // namespace wp
