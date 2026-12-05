#include "server/server.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <thread>

#include "core/clock.h"
#include "core/control.h"
#include "core/log.h"
#include "core/pairing_uri.h"
#include "core/protocol.h"

namespace wp {

using proto::Json;

namespace {

std::mt19937& rng() {
  static std::mt19937 gen{std::random_device{}()};
  return gen;
}
std::mutex g_rngMu;

uint32_t randomU32() {
  std::lock_guard<std::mutex> lk(g_rngMu);
  return std::uniform_int_distribution<uint32_t>()(rng());
}

// hid-playstation's DS4 player colours (the lightbar a real pad shows).
const uint8_t kPlayerColors[kMaxPlayers][3] = {
    {0x00, 0x00, 0x40}, {0x40, 0x00, 0x00}, {0x00, 0x40, 0x00}, {0x20, 0x00, 0x20}};

std::string jsonStr(const Json& j, const char* key, const std::string& def = std::string()) {
  auto it = j.find(key);
  return (it != j.end() && it->is_string()) ? it->get<std::string>() : def;
}

bool jsonInt(const Json& j, const char* key, int64_t& out) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_number()) return false;
  const double d = it->get<double>();
  if (!std::isfinite(d)) return false;
  out = static_cast<int64_t>(d);
  return true;
}

}  // namespace

std::string generatePin() {
  std::lock_guard<std::mutex> lk(g_rngMu);
  const unsigned v = std::uniform_int_distribution<unsigned>(0, 999999)(rng());
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%06u", v);
  return buf;
}

// ---------------------------------------------------------------------------

struct Session {
  net::Socket sock;
  net::Endpoint peer;
  enum class State { AwaitHello, Active } state = State::AwaitHello;
  proto::FrameDecoder decoder;
  std::string out;
  size_t outOff = 0;
  bool closeAfterFlush = false;
  int64_t createdMs = 0, lastRecvMs = 0, lastPingMs = 0;

  uint32_t id = 0;
  int slot = -1;
  std::string clientId, device, app, layout;
  double rttMs = -1;

  bool udpKnown = false;
  net::Endpoint udpEp;
  bool haveSeq = false;
  uint32_t lastSeq = 0;
  uint32_t pongSeq = 0;

  bool mouseBaseline = false;
  int32_t lastDx = 0, lastDy = 0, lastWheel = 0;
  double fracX = 0, fracY = 0;
  uint8_t mouseButtons = 0;
  bool absActive = false;
  uint16_t lastAbsX = 0, lastAbsY = 0;
  bool mouseUsed = false;

  int64_t lastInputMs = 0;
  uint64_t inputPackets = 0, outOfOrder = 0;
  int64_t rateWindowMs = 0;
  uint64_t rateWindowStart = 0;
  double inputRate = 0;

  uint8_t sentLarge = 0, sentSmall = 0;
  int64_t rumbleSentMs = 0;

  bool videoActive = false;
  VideoOutputInfo videoInfo;
};

struct Slot {
  bool used = false;
  std::string clientId;
  uint32_t session = 0;  // 0 while disconnected (grace period)
  int64_t graceUntil = 0;
  std::unique_ptr<IVirtualPad> pad;
  PadType type = PadType::DS4;
  std::string padError;
  uint32_t gen = 0;
  PadState last;
  bool neutral = true;
  uint8_t rumbleLarge = 0, rumbleSmall = 0;
  bool lightKnown = false;
  uint8_t light[3] = {0, 0, 0};
  RemapTable remap;
  std::string device;
};

struct FeedbackEvent {
  int slot;
  uint32_t gen;
  bool lightbar;
  uint8_t a, b, c;
};

struct PinGuard {
  int failures = 0;
  int64_t windowStart = 0;
  int64_t lockedUntil = 0;
};

struct Server::Impl {
  Config cfg;
  std::string pin;
  std::string name;
  std::unique_ptr<IPadBackend> pads;
  std::unique_ptr<IMouse> mouse;
  BackendInfo padInfo;
  int64_t padProbeMs = 0;
  std::string mouseError;

  net::Socket tcp, udp, disc;
  net::Waker waker;
  std::thread io;
  std::atomic<bool> stopping{false};
  std::atomic<bool> runningFlag{false};
  std::string startError;

  std::mutex cmdMu;
  std::vector<std::function<void()>> cmds;
  std::mutex fbMu;
  std::vector<FeedbackEvent> fbEvents;
  std::mutex viMu;
  std::vector<std::pair<uint32_t, VideoOutputInfo>> viEvents;

  std::unique_ptr<VideoStreamer> video;
  std::string videoUnsupported;

  std::vector<std::unique_ptr<Session>> sessions;
  std::map<uint32_t, Session*> byId;
  std::array<Slot, kMaxPlayers> slots;
  std::map<uint32_t, PinGuard> pinGuards;

  DisplayLayout layout;
  bool layoutOk = false;
  int64_t layoutMs = -100000;
  std::vector<net::NetInterface> ifaces;
  int64_t ifacesMs = -100000;
  std::string uri;
  bool discoveryOk = false;

  mutable std::mutex snapMu;
  ServerSnapshot snap;
  int64_t snapMs = 0;
  uint64_t snapGen = 0;

  // --- helpers -------------------------------------------------------------
  void post(std::function<void()> fn) {
    {
      std::lock_guard<std::mutex> lk(cmdMu);
      cmds.push_back(std::move(fn));
    }
    waker.wake();
  }

  Json featuresJson() const {
    Json f = Json::array();
    if (cfg.allowVideo && videoUnsupported.empty()) f.push_back("video");
    if (cfg.allowMouse) f.push_back("mouse");
    if (cfg.allowRumble) f.push_back("rumble");
    if (cfg.allowMotion) f.push_back("motion");
    return f;
  }

  void sendJson(Session& s, const Json& j) {
    if (!s.sock.valid()) return;
    s.out += proto::encodeControlFrame(j);
    flush(s);
  }

  // Returns false if the connection failed.
  bool flush(Session& s) {
    while (s.outOff < s.out.size()) {
      const int n = s.sock.send(s.out.data() + s.outOff, s.out.size() - s.outOff);
      if (n < 0) {
        if (net::isWouldBlock(net::lastError())) break;
        return false;
      }
      s.outOff += static_cast<size_t>(n);
    }
    if (s.outOff == s.out.size()) {
      s.out.clear();
      s.outOff = 0;
    } else if (s.outOff > 65536) {
      s.out.erase(0, s.outOff);
      s.outOff = 0;
    }
    return s.out.size() - s.outOff < 512 * 1024;
  }

  void refreshLayout(int64_t now, bool force = false) {
    if (!force && now - layoutMs < 3000) return;
    layoutMs = now;
    DisplayLayout l;
    layoutOk = queryDisplayLayout(l, nullptr);
    if (layoutOk) layout = l;
    std::string why;
    videoUnsupported = screenCaptureSupported(&why) ? std::string() : why;
  }

  const MonitorInfo* monitorAt(int idx) const {
    if (layout.monitors.empty()) return nullptr;
    if (idx < 0 || idx >= static_cast<int>(layout.monitors.size())) idx = 0;
    return &layout.monitors[static_cast<size_t>(idx)];
  }

  void refreshInterfaces(int64_t now, bool force = false) {
    if (!force && now - ifacesMs < 5000) return;
    ifacesMs = now;
    ifaces = net::enumerateIPv4(false);
    proto::PairingInfo info;
    for (const auto& n : ifaces) info.hosts.push_back(n.address);
    if (info.hosts.empty()) info.hosts.push_back("127.0.0.1");
    info.tcpPort = tcp.localEndpoint().port;
    info.udpPort = udp.localEndpoint().port;
    info.pin = pin;
    info.name = name;
    uri = proto::buildPairingUri(info);
  }

  void rebuildUri() {
    ifacesMs = -100000;
    refreshInterfaces(nowMs(), true);
  }

  PadType choosePad(int slotIdx, const std::string& layoutHint) const {
    const std::string& per = cfg.players[static_cast<size_t>(slotIdx)].pad;
    if (auto t = parsePadType(per)) return *t;
    if (auto t = parsePadType(cfg.defaultPad)) return *t;
    if (layoutHint == "xbox") return PadType::X360;
    return PadType::DS4;
  }

  bool createPad(int idx, PadType type, std::string* err) {
    Slot& sl = slots[static_cast<size_t>(idx)];
    sl.pad.reset();
    const uint32_t gen = ++sl.gen;
    PadFeedback fb;
    fb.rumble = [this, idx, gen](uint8_t large, uint8_t small) {
      {
        std::lock_guard<std::mutex> lk(fbMu);
        fbEvents.push_back(FeedbackEvent{idx, gen, false, large, small, 0});
      }
      waker.wake();
    };
    fb.lightbar = [this, idx, gen](uint8_t r, uint8_t g, uint8_t b) {
      {
        std::lock_guard<std::mutex> lk(fbMu);
        fbEvents.push_back(FeedbackEvent{idx, gen, true, r, g, b});
      }
      waker.wake();
    };
    sl.type = type;
    sl.rumbleLarge = sl.rumbleSmall = 0;
    sl.lightKnown = false;
    sl.pad = pads->create(type, idx + 1, std::move(fb), err);
    sl.last = PadState{};
    sl.neutral = true;
    if (!sl.pad) {
      sl.padError = err ? *err : "failed to create the virtual pad";
      return false;
    }
    sl.padError.clear();
    sl.pad->submit(sl.last);
    return true;
  }

  void setNeutral(Slot& sl) {
    if (sl.neutral) return;
    sl.last = PadState{};
    if (sl.pad) sl.pad->submit(sl.last);
    sl.neutral = true;
  }

  uint8_t combinedMouseButtons() const {
    uint8_t m = 0;
    for (const auto& s : sessions) m |= s->mouseButtons;
    return m;
  }

  void releaseMouse(Session& s) {
    if (s.mouseButtons) {
      s.mouseButtons = 0;
      mouse->setButtons(combinedMouseButtons());
    }
    s.absActive = false;
  }

  void updateRumble(Session& s, int64_t now, bool force) {
    if (s.slot < 0 || s.state != Session::State::Active) return;
    const Slot& sl = slots[static_cast<size_t>(s.slot)];
    const uint8_t l = cfg.allowRumble ? sl.rumbleLarge : 0;
    const uint8_t sm = cfg.allowRumble ? sl.rumbleSmall : 0;
    const bool changed = l != s.sentLarge || sm != s.sentSmall;
    const bool refresh = (l || sm) && now - s.rumbleSentMs >= kRumbleRefreshMs;
    if (changed || refresh || force) {
      Json j;
      j["type"] = "rumble";
      j["l"] = l;
      j["s"] = sm;
      sendJson(s, j);
      s.sentLarge = l;
      s.sentSmall = sm;
      s.rumbleSentMs = now;
    }
  }

  void sendLightbar(Session& s) {
    if (s.slot < 0) return;
    const Slot& sl = slots[static_cast<size_t>(s.slot)];
    const uint8_t* c = sl.lightKnown ? sl.light : kPlayerColors[s.slot];
    Json j;
    j["type"] = "lightbar";
    j["r"] = c[0];
    j["g"] = c[1];
    j["b"] = c[2];
    sendJson(s, j);
  }

  void sendVideoInfo(Session& s, const VideoOutputInfo& info) {
    Json j;
    j["type"] = "video_info";
    j["active"] = info.active;
    if (info.active) {
      j["codec"] = "mjpeg";
      j["w"] = info.width;
      j["h"] = info.height;
      j["fps"] = info.fps;
    } else if (!info.reason.empty()) {
      j["reason"] = info.reason;
    }
    sendJson(s, j);
  }

  void sendReject(Session& s, const char* reason) {
    Json j;
    j["type"] = "reject";
    j["reason"] = reason;
    sendJson(s, j);
    s.closeAfterFlush = true;
    WP_INFO("Rejected %s: %s", s.peer.ipStr().c_str(), reason);
  }

  // Detaches a session from its slot. `graceful` keeps the slot and pad for
  // the grace period.
  void detach(Session& s, const char* why, bool keepSlot) {
    if (video && s.videoActive) video->unsubscribe(s.id);
    s.videoActive = false;
    releaseMouse(s);
    if (s.id) byId.erase(s.id);
    if (s.slot >= 0) {
      Slot& sl = slots[static_cast<size_t>(s.slot)];
      if (sl.session == s.id) {
        sl.session = 0;
        setNeutral(sl);
        if (keepSlot) {
          sl.graceUntil = nowMs() + kGracePeriodMs;
          WP_INFO("Player %d disconnected (%s); keeping the slot for %d s", s.slot + 1, why,
                  static_cast<int>(kGracePeriodMs / 1000));
        } else {
          releaseSlot(s.slot, why);
        }
      }
      s.slot = -1;
    }
    s.id = 0;
  }

  void releaseSlot(int idx, const char* why) {
    Slot& sl = slots[static_cast<size_t>(idx)];
    if (!sl.used) return;
    sl.pad.reset();
    const RemapTable remap = sl.remap;
    const uint32_t gen = sl.gen;
    sl = Slot{};
    sl.gen = gen;
    sl.remap = remap;
    WP_INFO("Player %d slot released (%s)", idx + 1, why);
  }

  // --- control messages ----------------------------------------------------
  void handleHello(Session& s, const Json& m) {
    const int64_t now = nowMs();
    int64_t protoVer = 0;
    if (!jsonInt(m, "proto", protoVer) || protoVer != proto::kProtoVersion) {
      sendReject(s, "proto");
      return;
    }
    PinGuard& g = pinGuards[s.peer.ip];
    if (now < g.lockedUntil) {
      sendReject(s, "bad_pin");
      return;
    }
    if (jsonStr(m, "pin") != pin) {
      if (now - g.windowStart > 60000) {
        g.windowStart = now;
        g.failures = 0;
      }
      if (++g.failures >= 5) {
        g.lockedUntil = now + 30000;
        WP_WARN("Too many wrong PINs from %s; ignoring it for 30 s", s.peer.ipStr().c_str());
      }
      sendReject(s, "bad_pin");
      return;
    }
    g = PinGuard{};

    s.clientId = jsonStr(m, "client_id");
    s.device = jsonStr(m, "device", "Phone");
    s.app = jsonStr(m, "app");
    s.layout = jsonStr(m, "layout");

    // Same client_id: give back the old slot (taking over a stale session).
    int idx = -1;
    if (!s.clientId.empty()) {
      for (int i = 0; i < kMaxPlayers; ++i) {
        Slot& sl = slots[static_cast<size_t>(i)];
        if (sl.used && sl.clientId == s.clientId) {
          idx = i;
          break;
        }
      }
    }
    if (idx >= 0 && slots[static_cast<size_t>(idx)].session != 0) {
      const uint32_t oldId = slots[static_cast<size_t>(idx)].session;
      auto it = byId.find(oldId);
      if (it != byId.end()) {
        Session& old = *it->second;
        WP_INFO("Player %d reconnected from %s; replacing the old connection", idx + 1,
                s.peer.ipStr().c_str());
        detach(old, "replaced", true);
        old.closeAfterFlush = true;
        old.sock.close();
      }
      slots[static_cast<size_t>(idx)].session = 0;
    }
    bool fresh = false;
    if (idx < 0) {
      for (int i = 0; i < kMaxPlayers; ++i) {
        if (!slots[static_cast<size_t>(i)].used) {
          idx = i;
          fresh = true;
          break;
        }
      }
    }
    if (idx < 0) {
      sendReject(s, "full");
      return;
    }
    Slot& sl = slots[static_cast<size_t>(idx)];
    if (fresh) {
      sl.used = true;
      sl.clientId = s.clientId;
      sl.remap = cfg.players[static_cast<size_t>(idx)].remap;
    }
    if (!sl.pad) {
      std::string err;
      if (!createPad(idx, choosePad(idx, s.layout), &err)) {
        WP_ERROR("Player %d: cannot create the virtual pad: %s", idx + 1, err.c_str());
        if (fresh) releaseSlot(idx, "pad creation failed");
        sendReject(s, "busy");
        return;
      }
    }
    uint32_t id;
    do {
      id = randomU32();
    } while (id == 0 || byId.count(id));
    s.id = id;
    s.slot = idx;
    s.state = Session::State::Active;
    sl.session = id;
    sl.graceUntil = 0;
    sl.device = s.device;
    byId[id] = &s;

    refreshLayout(now);
    const MonitorInfo* mon = monitorAt(cfg.videoMonitor);
    Json w;
    w["type"] = "welcome";
    w["proto"] = proto::kProtoVersion;
    w["session"] = id;
    w["udp_port"] = udp.localEndpoint().port;
    w["server"] = name;
    w["player"] = idx + 1;
    w["pad"] = padTypeId(sl.type);
    w["screen"] = {{"w", mon ? mon->rect.w : 1920}, {"h", mon ? mon->rect.h : 1080}};
    w["features"] = featuresJson();
    sendJson(s, w);
    if (sl.type == PadType::DS4) sendLightbar(s);
    if (sl.rumbleLarge || sl.rumbleSmall) updateRumble(s, now, true);
    WP_INFO("Player %d connected: %s (%s, app %s, layout %s) -> virtual %s%s", idx + 1,
            s.device.c_str(), s.peer.ipStr().c_str(), s.app.empty() ? "?" : s.app.c_str(),
            s.layout.empty() ? "?" : s.layout.c_str(), padTypeLabel(sl.type),
            fresh ? "" : " (resumed)");
  }

  void handleActive(Session& s, const std::string& type, const Json& m) {
    const int64_t now = nowMs();
    if (type == "ping") {
      Json j;
      j["type"] = "pong";
      j["t"] = m.contains("t") ? m["t"] : Json(0);
      sendJson(s, j);
    } else if (type == "pong") {
      int64_t t;
      if (jsonInt(m, "t", t)) {
        const double rtt = static_cast<double>(now - t);
        if (rtt >= 0 && rtt < 60000) s.rttMs = s.rttMs < 0 ? rtt : s.rttMs * 0.7 + rtt * 0.3;
      }
    } else if (type == "video_start") {
      VideoParams p;
      int64_t v;
      if (jsonInt(m, "max_w", v) && v > 0) p.maxW = static_cast<int>(std::min<int64_t>(v, 8192));
      if (jsonInt(m, "max_h", v) && v > 0) p.maxH = static_cast<int>(std::min<int64_t>(v, 8192));
      if (jsonInt(m, "fps", v) && v > 0) p.fps = static_cast<int>(std::min<int64_t>(v, 120));
      if (jsonInt(m, "quality", v)) p.quality = static_cast<int>(std::max<int64_t>(1, std::min<int64_t>(v, 100)));
      VideoOutputInfo info;
      if (!cfg.allowVideo) {
        info.reason = "video sync is turned off on the PC";
      } else {
        refreshLayout(now);
        if (!videoUnsupported.empty()) {
          info.reason = videoUnsupported;
        } else {
          info = video->subscribe(s.id, p);
          if (info.active && s.udpKnown) video->setEndpoint(s.id, s.udpEp);
        }
      }
      s.videoActive = info.active;
      s.videoInfo = info;
      sendVideoInfo(s, info);
      if (info.active)
        WP_INFO("Player %d: video sync on, %dx%d @ %d fps, q%d", s.slot + 1, info.width,
                info.height, info.fps, p.quality);
      else
        WP_INFO("Player %d: video sync refused: %s", s.slot + 1, info.reason.c_str());
    } else if (type == "video_stop") {
      if (s.videoActive) video->unsubscribe(s.id);
      s.videoActive = false;
      s.videoInfo = VideoOutputInfo{};
      sendVideoInfo(s, s.videoInfo);
    } else if (type == "set_pad") {
      auto t = parsePadType(jsonStr(m, "pad"));
      // changePad() notifies the phone when the type actually changes;
      // otherwise answer with the current type here.
      if (t && s.slot >= 0 && slots[static_cast<size_t>(s.slot)].type != *t) {
        changePad(s.slot, *t);
      } else if (s.slot >= 0) {
        Json j;
        j["type"] = "pad";
        j["pad"] = padTypeId(slots[static_cast<size_t>(s.slot)].type);
        sendJson(s, j);
      }
    } else if (type == "bye") {
      WP_INFO("Player %d said bye", s.slot + 1);
      detach(s, "bye", true);
      s.closeAfterFlush = true;
    }
    // Unknown types are ignored.
  }

  void changePad(int idx, PadType type) {
    Slot& sl = slots[static_cast<size_t>(idx)];
    if (!sl.used) return;
    if (sl.pad && sl.type == type) return;
    std::string err;
    if (!createPad(idx, type, &err)) {
      WP_ERROR("Player %d: cannot create %s pad: %s", idx + 1, padTypeLabel(type), err.c_str());
      // Try to restore the previous type.
      const PadType other = type == PadType::DS4 ? PadType::X360 : PadType::DS4;
      createPad(idx, other, nullptr);
    }
    if (sl.session) {
      auto it = byId.find(sl.session);
      if (it != byId.end()) {
        Json j;
        j["type"] = "pad";
        j["pad"] = padTypeId(sl.type);
        sendJson(*it->second, j);
        if (sl.type == PadType::DS4) sendLightbar(*it->second);
        it->second->sentLarge = it->second->sentSmall = 0;
        updateRumble(*it->second, nowMs(), true);
      }
    }
  }

  // --- UDP -----------------------------------------------------------------
  void handleUdp(const uint8_t* data, size_t len, const net::Endpoint& from) {
    proto::Header h;
    if (!proto::parseHeader(data, len, h)) return;
    auto it = byId.find(h.session);
    if (it == byId.end()) return;
    Session& s = *it->second;
    if (from.ip != s.peer.ip) return;  // must come from the TCP peer's address
    if (!s.udpKnown || s.udpEp != from) {
      s.udpKnown = true;
      s.udpEp = from;
      if (s.videoActive) video->setEndpoint(s.id, from);
    }
    const int64_t now = nowMs();
    if (h.rawType == static_cast<uint8_t>(proto::PacketType::Input)) {
      proto::InputPacket in;
      if (!proto::decodeInput(data, len, in)) return;
      handleInput(s, in, now);
    } else if (h.rawType == static_cast<uint8_t>(proto::PacketType::Ping)) {
      proto::PingPacket p;
      if (!proto::decodePing(data, len, proto::PacketType::Ping, p)) return;
      proto::PingPacket pong{s.id, s.pongSeq++, p.t};
      uint8_t buf[proto::kPingSize];
      proto::encodePing(proto::PacketType::Pong, pong, buf, sizeof(buf));
      udp.sendTo(buf, sizeof(buf), from);
    }
  }

  void handleInput(Session& s, const proto::InputPacket& in, int64_t now) {
    if (s.haveSeq && !proto::seqNewer(in.seq, s.lastSeq)) {
      ++s.outOfOrder;
      return;
    }
    s.haveSeq = true;
    s.lastSeq = in.seq;
    s.lastInputMs = now;
    ++s.inputPackets;
    if (s.slot < 0) return;
    Slot& sl = slots[static_cast<size_t>(s.slot)];

    PadState st = padStateFromInput(in, sl.remap, cfg.allowMotion);
    if (sl.neutral || st != sl.last) {
      if (sl.pad) sl.pad->submit(st);
      sl.last = st;
      sl.neutral = false;
    }
    handleMouse(s, in);
  }

  void handleMouse(Session& s, const proto::InputPacket& in) {
    if (!s.mouseBaseline) {
      s.mouseBaseline = true;
      s.lastDx = in.mouse_dx_total;
      s.lastDy = in.mouse_dy_total;
      s.lastWheel = in.wheel_total;
      // Buttons are applied on change; the first packet's state counts as a
      // change only if something is pressed.
    }
    const int32_t dx = proto::totalDelta(in.mouse_dx_total, s.lastDx);
    const int32_t dy = proto::totalDelta(in.mouse_dy_total, s.lastDy);
    const int32_t dw = proto::totalDelta(in.wheel_total, s.lastWheel);
    s.lastDx = in.mouse_dx_total;
    s.lastDy = in.mouse_dy_total;
    s.lastWheel = in.wheel_total;
    const bool abs = (in.flags & proto::inflag::AbsPointerActive) != 0;
    const uint8_t buttons = in.mouse_buttons & 7;
    if (!cfg.allowMouse) return;
    const bool absMoved = abs && (!s.absActive || in.abs_x != s.lastAbsX || in.abs_y != s.lastAbsY);
    if (dx == 0 && dy == 0 && dw == 0 && !absMoved && buttons == s.mouseButtons) {
      s.absActive = abs;
      return;
    }
    std::string err;
    if (!mouse->ensureReady(&err)) {
      if (mouseError != err) {
        mouseError = err;
        WP_WARN("Mouse passthrough unavailable: %s", err.c_str());
      }
      return;
    }
    mouseError.clear();
    s.mouseUsed = true;
    if (dx || dy) {
      s.fracX += dx * cfg.mouseSensitivity;
      s.fracY += dy * cfg.mouseSensitivity;
      const int ix = static_cast<int>(s.fracX), iy = static_cast<int>(s.fracY);
      s.fracX -= ix;
      s.fracY -= iy;
      if (ix || iy) mouse->moveRelative(ix, iy);
    }
    if (absMoved) {
      const int idx = cfg.mouseMonitor >= 0 ? cfg.mouseMonitor : cfg.videoMonitor;
      if (const MonitorInfo* mon = monitorAt(idx))
        mouse->moveAbsolute(in.abs_x, in.abs_y, mon->rect, layout.desktop);
      s.lastAbsX = in.abs_x;
      s.lastAbsY = in.abs_y;
    }
    s.absActive = abs;
    if (dw) mouse->wheel(dw);
    if (buttons != s.mouseButtons) {
      s.mouseButtons = buttons;
      mouse->setButtons(combinedMouseButtons());
    }
  }

  // --- the IO loop ---------------------------------------------------------
  void readSession(Session& s, int64_t now) {
    uint8_t buf[16384];
    for (int iter = 0; iter < 16; ++iter) {
      const int n = s.sock.recv(buf, sizeof(buf));
      if (n == 0) {
        closeSession(s, "connection closed", true);
        return;
      }
      if (n < 0) {
        if (net::isWouldBlock(net::lastError())) break;
        closeSession(s, "connection error", true);
        return;
      }
      s.lastRecvMs = now;
      s.decoder.feed(buf, static_cast<size_t>(n));
      std::string body;
      for (;;) {
        const auto st = s.decoder.next(body);
        if (st == proto::FrameDecoder::Status::NeedMore) break;
        if (st == proto::FrameDecoder::Status::Error) {
          closeSession(s, "bad frame length", true);
          return;
        }
        Json m;
        std::string type;
        if (!proto::parseControlMessage(body, m, type)) {
          closeSession(s, "invalid JSON", true);
          return;
        }
        if (s.state == Session::State::AwaitHello) {
          if (type == "hello") handleHello(s, m);
        } else {
          handleActive(s, type, m);
        }
        if (s.closeAfterFlush || !s.sock.valid()) return;
      }
      if (n < static_cast<int>(sizeof(buf))) break;
    }
  }

  void closeSession(Session& s, const char* why, bool keepSlot) {
    if (s.state == Session::State::Active) detach(s, why, keepSlot);
    s.sock.close();
  }

  void runCommands() {
    std::vector<std::function<void()>> todo;
    {
      std::lock_guard<std::mutex> lk(cmdMu);
      todo.swap(cmds);
    }
    for (auto& fn : todo) fn();

    std::vector<FeedbackEvent> fb;
    {
      std::lock_guard<std::mutex> lk(fbMu);
      fb.swap(fbEvents);
    }
    const int64_t now = nowMs();
    for (const auto& e : fb) {
      Slot& sl = slots[static_cast<size_t>(e.slot)];
      if (!sl.used || sl.gen != e.gen) continue;
      if (e.lightbar) {
        sl.lightKnown = true;
        sl.light[0] = e.a;
        sl.light[1] = e.b;
        sl.light[2] = e.c;
        if (auto it = byId.find(sl.session); it != byId.end()) sendLightbar(*it->second);
      } else {
        sl.rumbleLarge = e.a;
        sl.rumbleSmall = e.b;
        if (auto it = byId.find(sl.session); it != byId.end()) updateRumble(*it->second, now, false);
      }
    }

    std::vector<std::pair<uint32_t, VideoOutputInfo>> vi;
    {
      std::lock_guard<std::mutex> lk(viMu);
      vi.swap(viEvents);
    }
    for (auto& e : vi) {
      auto it = byId.find(e.first);
      if (it == byId.end() || !it->second->videoActive) continue;
      it->second->videoInfo = e.second;
      it->second->videoActive = e.second.active;
      sendVideoInfo(*it->second, e.second);
    }
  }

  void timers(int64_t now) {
    for (auto& sp : sessions) {
      Session& s = *sp;
      if (!s.sock.valid()) continue;
      if (s.state == Session::State::AwaitHello) {
        if (now - s.createdMs > kLivenessTimeoutMs) closeSession(s, "no hello", false);
        continue;
      }
      if (now - s.lastRecvMs > kLivenessTimeoutMs) {
        closeSession(s, "timeout", true);
        continue;
      }
      if (now - s.lastPingMs >= kPingIntervalMs) {
        s.lastPingMs = now;
        Json j;
        j["type"] = "ping";
        j["t"] = now;
        sendJson(s, j);
      }
      if (s.slot >= 0) {
        Slot& sl = slots[static_cast<size_t>(s.slot)];
        if (!sl.neutral && now - s.lastInputMs > kStaleInputMs) {
          setNeutral(sl);
          releaseMouse(s);
        }
        updateRumble(s, now, false);
      }
      // Input rate over ~1 s windows.
      if (now - s.rateWindowMs >= 1000) {
        const double dt = (now - s.rateWindowMs) / 1000.0;
        s.inputRate = s.rateWindowMs ? (s.inputPackets - s.rateWindowStart) / dt : 0;
        s.rateWindowMs = now;
        s.rateWindowStart = s.inputPackets;
      }
    }
    for (int i = 0; i < kMaxPlayers; ++i) {
      Slot& sl = slots[static_cast<size_t>(i)];
      if (sl.used && sl.session == 0 && sl.graceUntil && now >= sl.graceUntil)
        releaseSlot(i, "grace period over");
    }
    for (auto it = pinGuards.begin(); it != pinGuards.end();) {
      if (now - it->second.windowStart > 120000 && now > it->second.lockedUntil)
        it = pinGuards.erase(it);
      else
        ++it;
    }
    if (now - padProbeMs > 3000) {
      padProbeMs = now;
      padInfo = pads->probe();
    }
  }

  void publish(int64_t now, bool force = false) {
    if (!force && now - snapMs < 20) return;
    snapMs = now;
    ServerSnapshot s;
    s.running = runningFlag;
    s.error = startError;
    s.name = name;
    s.pin = pin;
    s.uri = uri;
    s.interfaces = ifaces;
    s.tcpPort = tcp.valid() ? tcp.localEndpoint().port : cfg.tcpPort;
    s.udpPort = udp.valid() ? udp.localEndpoint().port : cfg.udpPort;
    s.discoveryPort = disc.valid() ? disc.localEndpoint().port : cfg.discoveryPort;
    s.discovery = cfg.discovery;
    s.discoveryOk = discoveryOk;
    s.allowVideo = cfg.allowVideo;
    s.allowMouse = cfg.allowMouse;
    s.allowRumble = cfg.allowRumble;
    s.allowMotion = cfg.allowMotion;
    s.defaultPad = cfg.defaultPad;
    s.padBackend = padInfo;
    s.mouseError = mouseError;
    s.videoUnsupported = videoUnsupported;
    if (video) s.video = video->stats();
    s.display = layout;
    s.videoMonitor = cfg.videoMonitor;
    s.mouseMonitor = cfg.mouseMonitor;
    s.videoMaxFps = cfg.videoMaxFps;
    s.videoShowCursor = cfg.videoShowCursor;
    s.mouseSensitivity = cfg.mouseSensitivity;
    for (int i = 0; i < kMaxPlayers; ++i) {
      const Slot& sl = slots[static_cast<size_t>(i)];
      PlayerSnapshot& p = s.players[static_cast<size_t>(i)];
      p.player = i + 1;
      p.remap = sl.used ? sl.remap : cfg.players[static_cast<size_t>(i)].remap;
      if (!sl.used) continue;
      p.occupied = true;
      p.clientId = sl.clientId;
      p.device = sl.device;
      p.padType = sl.type;
      p.padReady = sl.pad != nullptr;
      if (sl.pad) {
        p.padName = sl.pad->deviceName();
        p.padDetails = sl.pad->details();
      }
      p.padError = sl.padError;
      p.state = sl.last;
      p.rumbleLarge = sl.rumbleLarge;
      p.rumbleSmall = sl.rumbleSmall;
      p.lightbarKnown = sl.lightKnown;
      std::copy(sl.light, sl.light + 3, p.lightbar);
      if (sl.session == 0) {
        p.graceRemainingMs = std::max<int64_t>(0, sl.graceUntil - now);
        continue;
      }
      auto it = byId.find(sl.session);
      if (it == byId.end()) continue;
      const Session& ss = *it->second;
      p.connected = true;
      ++s.connectedCount;
      p.address = ss.peer.ipStr();
      p.app = ss.app;
      p.layout = ss.layout;
      p.rttMs = ss.rttMs;
      p.inputRate = ss.inputRate;
      p.lastInputAgeMs = ss.lastInputMs ? now - ss.lastInputMs : -1;
      p.inputPackets = ss.inputPackets;
      p.outOfOrder = ss.outOfOrder;
      p.udpKnown = ss.udpKnown;
      p.videoActive = ss.videoActive;
      p.videoW = ss.videoInfo.width;
      p.videoH = ss.videoInfo.height;
      p.videoFps = ss.videoInfo.fps;
      p.mouseUsed = ss.mouseUsed;
    }
    std::lock_guard<std::mutex> lk(snapMu);
    s.generation = ++snapGen;
    snap = std::move(s);
  }

  bool openDiscovery() {
    disc.close();
    discoveryOk = false;
    if (!cfg.discovery) return true;
    disc = net::Socket::udp();
    if (!disc.valid()) return false;
    disc.setReuseAddr(true);
    if (!disc.bind(net::Endpoint{0, cfg.discoveryPort})) {
      WP_WARN("Discovery: cannot bind UDP %u: %s", cfg.discoveryPort,
              net::errorString(net::lastError()).c_str());
      disc.close();
      return false;
    }
    disc.setNonBlocking(true);
    disc.setBroadcast(true);
    discoveryOk = true;
    return true;
  }

  void handleDiscovery() {
    uint8_t buf[512];
    net::Endpoint from;
    for (int i = 0; i < 32; ++i) {
      const int n = disc.recvFrom(buf, sizeof(buf), from);
      if (n < 0) break;
      if (static_cast<size_t>(n) != proto::kDiscoverProbeLen ||
          std::memcmp(buf, proto::kDiscoverProbe, proto::kDiscoverProbeLen) != 0)
        continue;
      Json j;
      j["type"] = "server";
      j["proto"] = proto::kProtoVersion;
      j["name"] = name;
      j["tcp"] = tcp.localEndpoint().port;
      j["udp"] = udp.localEndpoint().port;
      const std::string body = j.dump();
      disc.sendTo(body.data(), body.size(), from);
      WP_DEBUG("Discovery reply to %s", from.str().c_str());
    }
  }

  void acceptAll(int64_t now) {
    for (int i = 0; i < 8; ++i) {
      net::Endpoint peer;
      net::Socket c = tcp.accept(&peer);
      if (!c.valid()) break;
      c.setNonBlocking(true);
      c.setNoDelay(true);
      auto s = std::make_unique<Session>();
      s->sock = std::move(c);
      s->peer = peer;
      s->createdMs = s->lastRecvMs = s->lastPingMs = now;
      WP_DEBUG("TCP connection from %s", peer.str().c_str());
      sessions.push_back(std::move(s));
    }
  }

  void loop() {
    std::vector<net::PollItem> items;
    std::vector<Session*> polled;
    uint8_t buf[2048];
    while (!stopping) {
      items.clear();
      polled.clear();
      items.push_back({waker.handle(), net::kPollIn, 0});
      items.push_back({tcp.handle(), net::kPollIn, 0});
      items.push_back({udp.handle(), net::kPollIn, 0});
      const bool haveDisc = disc.valid();
      if (haveDisc) items.push_back({disc.handle(), net::kPollIn, 0});
      const size_t firstSession = items.size();
      for (auto& sp : sessions) {
        if (!sp->sock.valid()) continue;
        short ev = net::kPollIn;
        if (sp->outOff < sp->out.size()) ev |= net::kPollOut;
        items.push_back({sp->sock.handle(), ev, 0});
        polled.push_back(sp.get());
      }
      net::poll(items.data(), items.size(), 20);
      const int64_t now = nowMs();

      if (items[0].revents) waker.drain();
      runCommands();
      if (items[1].revents & net::kPollIn) acceptAll(now);
      if (items[2].revents & net::kPollIn) {
        for (int i = 0; i < 512; ++i) {
          net::Endpoint from;
          const int n = udp.recvFrom(buf, sizeof(buf), from);
          if (n < 0) break;
          handleUdp(buf, static_cast<size_t>(n), from);
        }
      }
      if (haveDisc && (items[3].revents & net::kPollIn)) handleDiscovery();
      for (size_t i = 0; i < polled.size(); ++i) {
        Session& s = *polled[i];
        const short rev = items[firstSession + i].revents;
        if (!s.sock.valid()) continue;
        if (rev & (net::kPollIn | net::kPollHup | net::kPollErr)) readSession(s, now);
        if (s.sock.valid() && (s.outOff < s.out.size())) {
          if (!flush(s)) closeSession(s, "send failed", true);
        }
        if (s.sock.valid() && s.closeAfterFlush && s.outOff >= s.out.size()) {
          closeSession(s, "closed", true);
        }
      }
      timers(now);
      refreshLayout(now);
      refreshInterfaces(now);
      // Drop closed sessions.
      sessions.erase(std::remove_if(sessions.begin(), sessions.end(),
                                    [](const std::unique_ptr<Session>& s) { return !s->sock.valid(); }),
                     sessions.end());
      publish(now);
    }
    shutdownAll();
  }

  void shutdownAll() {
    for (auto& sp : sessions) {
      Session& s = *sp;
      if (!s.sock.valid()) continue;
      if (s.state == Session::State::Active) {
        Json j;
        j["type"] = "bye";
        j["reason"] = "server_shutdown";
        sendJson(s, j);
      }
      // Best effort: give the bye a moment to leave.
      const int64_t until = nowMs() + 200;
      while (s.outOff < s.out.size() && nowMs() < until) {
        if (!flush(s)) break;
        net::PollItem it{s.sock.handle(), net::kPollOut, 0};
        net::poll(&it, 1, 20);
      }
      closeSession(s, "server shutdown", false);
    }
    sessions.clear();
    byId.clear();
    if (video) video->unsubscribeAll();
    for (int i = 0; i < kMaxPlayers; ++i) releaseSlot(i, "server shutdown");
    mouse->shutdown();
    runningFlag = false;
    publish(nowMs(), true);
  }

  void broadcastFeatures() {
    for (auto& sp : sessions) {
      if (sp->state != Session::State::Active || !sp->sock.valid()) continue;
      Json j;
      j["type"] = "features";
      j["features"] = featuresJson();
      sendJson(*sp, j);
    }
  }
};

// ---------------------------------------------------------------------------

Server::Server(const Config& cfg, std::unique_ptr<IPadBackend> pads, std::unique_ptr<IMouse> mouse)
    : impl_(new Impl) {
  impl_->cfg = cfg;
  impl_->pads = pads ? std::move(pads) : createNullPadBackend();
  impl_->mouse = mouse ? std::move(mouse) : createNullMouse();
  impl_->pin = generatePin();
  impl_->name = cfg.serverName.empty() ? net::hostName() : cfg.serverName;
}

Server::~Server() { stop(); }

bool Server::start(std::string* err) {
  Impl& im = *impl_;
  if (im.io.joinable()) return true;
  net::initialize();
  auto fail = [&](const std::string& what) {
    im.startError = what + ": " + net::errorString(net::lastError());
    if (err) *err = im.startError;
    WP_ERROR("%s", im.startError.c_str());
    im.tcp.close();
    im.udp.close();
    im.disc.close();
    im.publish(nowMs(), true);
    return false;
  };
  if (!im.waker.open()) return fail("cannot create the wake socket");
  im.tcp = net::Socket::tcp();
  if (!im.tcp.valid()) return fail("cannot create a TCP socket");
  im.tcp.setReuseAddr(true);
  if (!im.tcp.bind(net::Endpoint{0, im.cfg.tcpPort}))
    return fail("cannot listen on TCP port " + std::to_string(im.cfg.tcpPort));
  if (!im.tcp.listen(8)) return fail("listen() failed");
  im.tcp.setNonBlocking(true);
  im.udp = net::Socket::udp();
  if (!im.udp.valid()) return fail("cannot create a UDP socket");
  if (!im.udp.bind(net::Endpoint{0, im.cfg.udpPort}))
    return fail("cannot bind UDP port " + std::to_string(im.cfg.udpPort));
  im.udp.setNonBlocking(true);
  im.udp.setRecvBuffer(1 << 20);
  im.udp.setSendBuffer(4 << 20);
  im.openDiscovery();

  im.video = std::make_unique<VideoStreamer>(im.udp.handle());
  im.video->setMonitor(im.cfg.videoMonitor);
  im.video->setMaxFps(im.cfg.videoMaxFps);
  im.video->setDrawCursor(im.cfg.videoShowCursor);
  Impl* self = impl_.get();
  im.video->onInfoChanged = [self](uint32_t session, const VideoOutputInfo& info) {
    {
      std::lock_guard<std::mutex> lk(self->viMu);
      self->viEvents.emplace_back(session, info);
    }
    self->waker.wake();
  };

  im.padInfo = im.pads->probe();
  im.padProbeMs = nowMs();
  if (im.padInfo.status != BackendStatus::Ok)
    WP_WARN("Virtual pads unavailable (%s): %s", im.padInfo.name.c_str(), im.padInfo.problem.c_str());
  im.refreshLayout(nowMs(), true);
  im.refreshInterfaces(nowMs(), true);
  im.startError.clear();
  im.stopping = false;
  im.runningFlag = true;
  im.publish(nowMs(), true);
  WP_INFO("Listening on TCP %u, UDP %u%s (name \"%s\")", im.tcp.localEndpoint().port,
          im.udp.localEndpoint().port,
          im.discoveryOk ? (", discovery UDP " + std::to_string(im.disc.localEndpoint().port)).c_str()
                         : "",
          im.name.c_str());
  im.io = std::thread([self] { self->loop(); });
  return true;
}

void Server::stop() {
  Impl& im = *impl_;
  if (!im.io.joinable()) return;
  im.stopping = true;
  im.waker.wake();
  im.io.join();
  im.video.reset();
  im.tcp.close();
  im.udp.close();
  im.disc.close();
  WP_INFO("Server stopped");
}

bool Server::running() const { return impl_->runningFlag; }

ServerSnapshot Server::snapshot() const {
  std::lock_guard<std::mutex> lk(impl_->snapMu);
  return impl_->snap;
}

uint16_t Server::tcpPort() const { return impl_->tcp.valid() ? impl_->tcp.localEndpoint().port : 0; }
uint16_t Server::udpPort() const { return impl_->udp.valid() ? impl_->udp.localEndpoint().port : 0; }
uint16_t Server::discoveryPort() const {
  return impl_->disc.valid() ? impl_->disc.localEndpoint().port : 0;
}

void Server::regeneratePin() {
  Impl* im = impl_.get();
  im->post([im] {
    im->pin = generatePin();
    im->rebuildUri();
    WP_INFO("New pairing PIN: %s", im->pin.c_str());
    im->publish(nowMs(), true);
  });
}

void Server::setPin(const std::string& pin) {
  if (!proto::isValidPin(pin)) return;
  Impl* im = impl_.get();
  if (!im->io.joinable()) {
    im->pin = pin;
    return;
  }
  im->post([im, pin] {
    im->pin = pin;
    im->rebuildUri();
    im->publish(nowMs(), true);
  });
}

void Server::kick(int player) {
  Impl* im = impl_.get();
  im->post([im, player] {
    const int idx = player - 1;
    if (idx < 0 || idx >= kMaxPlayers) return;
    Slot& sl = im->slots[static_cast<size_t>(idx)];
    if (!sl.used) return;
    if (auto it = im->byId.find(sl.session); it != im->byId.end()) {
      Session& s = *it->second;
      Json j;
      j["type"] = "bye";
      j["reason"] = "kicked";
      im->sendJson(s, j);
      im->detach(s, "kicked", false);
      s.closeAfterFlush = true;
    } else {
      im->releaseSlot(idx, "kicked");
    }
    WP_INFO("Player %d kicked", player);
    im->publish(nowMs(), true);
  });
}

void Server::setPadType(int player, PadType type) {
  Impl* im = impl_.get();
  im->post([im, player, type] {
    const int idx = player - 1;
    if (idx < 0 || idx >= kMaxPlayers) return;
    im->changePad(idx, type);
    im->publish(nowMs(), true);
  });
}

void Server::setRemap(int player, const RemapTable& remap) {
  Impl* im = impl_.get();
  im->post([im, player, remap] {
    const int idx = player - 1;
    if (idx < 0 || idx >= kMaxPlayers) return;
    im->cfg.players[static_cast<size_t>(idx)].remap = remap;
    im->slots[static_cast<size_t>(idx)].remap = remap;
    im->publish(nowMs(), true);
  });
}

void Server::setPermissions(bool v, bool m, bool r, bool mo) {
  Impl* im = impl_.get();
  im->post([im, v, m, r, mo] {
    const bool changed = im->cfg.allowVideo != v || im->cfg.allowMouse != m ||
                         im->cfg.allowRumble != r || im->cfg.allowMotion != mo;
    im->cfg.allowVideo = v;
    im->cfg.allowMouse = m;
    im->cfg.allowRumble = r;
    im->cfg.allowMotion = mo;
    if (!changed) return;
    const int64_t now = nowMs();
    for (auto& sp : im->sessions) {
      Session& s = *sp;
      if (s.state != Session::State::Active || !s.sock.valid()) continue;
      if (!v && s.videoActive) {
        im->video->unsubscribe(s.id);
        s.videoActive = false;
        VideoOutputInfo off;
        off.reason = "video sync was turned off on the PC";
        s.videoInfo = off;
        im->sendVideoInfo(s, off);
      }
      if (!m) im->releaseMouse(s);
      im->updateRumble(s, now, false);
    }
    im->broadcastFeatures();
    im->publish(now, true);
  });
}

void Server::setDiscovery(bool on) {
  Impl* im = impl_.get();
  im->post([im, on] {
    im->cfg.discovery = on;
    im->openDiscovery();
    im->publish(nowMs(), true);
  });
}

void Server::setVideoMonitor(int index) {
  Impl* im = impl_.get();
  im->post([im, index] {
    im->cfg.videoMonitor = index;
    if (im->video) im->video->setMonitor(index);
    im->publish(nowMs(), true);
  });
}

void Server::setVideoMaxFps(int fps) {
  Impl* im = impl_.get();
  im->post([im, fps] {
    im->cfg.videoMaxFps = fps;
    if (im->video) im->video->setMaxFps(fps);
    im->publish(nowMs(), true);
  });
}

void Server::setVideoShowCursor(bool on) {
  Impl* im = impl_.get();
  im->post([im, on] {
    im->cfg.videoShowCursor = on;
    if (im->video) im->video->setDrawCursor(on);
    im->publish(nowMs(), true);
  });
}

void Server::setMouseSensitivity(double s) {
  Impl* im = impl_.get();
  im->post([im, s] {
    im->cfg.mouseSensitivity = std::max(0.05, std::min(s, 20.0));
    im->publish(nowMs(), true);
  });
}

void Server::setMouseMonitor(int index) {
  Impl* im = impl_.get();
  im->post([im, index] {
    im->cfg.mouseMonitor = index;
    im->publish(nowMs(), true);
  });
}

void Server::setServerName(const std::string& n) {
  Impl* im = impl_.get();
  im->post([im, n] {
    im->cfg.serverName = n;
    im->name = n.empty() ? net::hostName() : n;
    im->rebuildUri();
    im->publish(nowMs(), true);
  });
}

void Server::setDefaultPad(const std::string& choice) {
  Impl* im = impl_.get();
  im->post([im, choice] {
    im->cfg.defaultPad = choice;
    im->publish(nowMs(), true);
  });
}

void Server::setPlayerPadChoice(int player, const std::string& choice) {
  Impl* im = impl_.get();
  im->post([im, player, choice] {
    const int idx = player - 1;
    if (idx < 0 || idx >= kMaxPlayers) return;
    im->cfg.players[static_cast<size_t>(idx)].pad = choice;
    if (auto t = parsePadType(choice)) im->changePad(idx, *t);
    im->publish(nowMs(), true);
  });
}

}  // namespace wp
