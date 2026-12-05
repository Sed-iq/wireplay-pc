// wireplay-fakephone: plays the phone's side of the Wireplay protocol for
// end-to-end testing. Connects with a QR URI or host+PIN, streams scripted
// INPUT packets, measures UDP PING latency, optionally subscribes to video
// sync (reassembles frames, reports fps/bytes, saves a JPEG) and prints the
// rumble / lightbar / pad messages it receives.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "core/clock.h"
#include "core/control.h"
#include "core/jpeg.h"
#include "core/pairing_uri.h"
#include "core/protocol.h"
#include "core/video_frag.h"
#include "net/socket.h"

using namespace wp;
using proto::Json;

namespace {

struct Options {
  std::string uri;
  std::vector<std::string> hosts;
  uint16_t port = proto::kDefaultTcpPort;
  std::string pin;
  double duration = 10;
  int rate = 120;
  bool pad = true, mouse = false, absMouse = false, motion = false, touch = false;
  std::string layout = "sony";
  std::string clientId;
  std::string device = "Fake Phone";
  std::string video;  // preset or WxH@FPS:Q
  std::string saveJpeg;
  std::string setPad;
  double setPadAfter = 2;
  double stopInputAfter = -1;  // seconds; -1 = never
  double pauseInputFor = 1.0;
  bool quiet = false;
  int absX = 32768, absY = 32768;
  bool sendBye = true;
  bool expectReject = false;
  int udpPingMs = 500;
};

void usage() {
  std::printf(
      "wireplay-fakephone - pretend to be the Wireplay phone app\n\n"
      "  --uri 'wireplay://connect?...'   pairing URI from the QR code\n"
      "  --host H[,H2]  --port P  --pin NNNNNN   manual pairing instead of --uri\n"
      "  --duration S        run time in seconds (default 10)\n"
      "  --rate HZ           INPUT packets per second (default 120, max 250)\n"
      "  --script LIST       comma list of: pad, mouse, abs, motion, touch, idle (default pad)\n"
      "  --layout sony|xbox  layout hint in hello (default sony)\n"
      "  --client-id ID      client_id to send (default random)\n"
      "  --device NAME       device name in hello\n"
      "  --video PRESET      low | balanced | high | WxH@FPS:Q  (subscribe to video sync)\n"
      "  --save-jpeg PATH    save the first complete video frame\n"
      "  --set-pad ds4|x360  send set_pad after --set-pad-after seconds (default 2)\n"
      "  --stop-input-after S  stop sending INPUT after S s for --pause-input-for s\n"
      "  --abs-pos X,Y       absolute pointer position for the abs script (0..65535)\n"
      "  --expect-reject     exit 0 if the server rejects us (for PIN tests)\n"
      "  --no-bye            drop the connection without saying bye\n"
      "  --quiet             fewer messages\n");
}

int64_t ms() { return nowMs(); }

struct Stats {
  std::vector<double> rtts;
  uint64_t inputsSent = 0, pingsSent = 0, pongs = 0;
  uint64_t rumbleMsgs = 0, lightbarMsgs = 0;
  int lastRumbleL = -1, lastRumbleS = -1;
  uint64_t videoFrames = 0, videoBytes = 0, videoPackets = 0;
  int64_t firstFrameMs = 0, lastFrameMs = 0;
  int videoW = 0, videoH = 0;
  bool savedJpeg = false;
  std::string padType;
  int player = 0;
  double tcpRtt = -1;
};

bool sendFrame(net::Socket& s, const Json& j) {
  const std::string f = proto::encodeControlFrame(j);
  size_t off = 0;
  while (off < f.size()) {
    int n = s.send(f.data() + off, f.size() - off);
    if (n < 0) {
      if (net::isWouldBlock(net::lastError())) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        continue;
      }
      return false;
    }
    off += static_cast<size_t>(n);
  }
  return true;
}

proto::InputPacket scriptedState(const Options& o, double t, int32_t& mx, int32_t& my) {
  proto::InputPacket in;
  const double pi = 3.14159265358979;
  if (o.pad) {
    // Press each button in turn: 150 ms down, 150 ms up.
    const int step = static_cast<int>(t / 0.3);
    const bool down = std::fmod(t, 0.3) < 0.15;
    if (down) in.buttons = 1u << (step % proto::btn::kCount);
    const double a = 2 * pi * t / 2.0;
    in.lx = static_cast<int16_t>(28000 * std::cos(a));
    in.ly = static_cast<int16_t>(28000 * std::sin(a));
    in.rx = static_cast<int16_t>(-28000 * std::cos(a));
    in.ry = static_cast<int16_t>(28000 * std::sin(a));
    const double tri = std::fabs(std::fmod(t, 1.5) / 0.75 - 1.0);  // 1..0..1
    in.l2 = static_cast<uint8_t>(255 * (1.0 - tri));
    in.r2 = static_cast<uint8_t>(255 * tri);
    if (in.l2 > 30) in.buttons |= proto::btn::L2;
    if (in.r2 > 30) in.buttons |= proto::btn::R2;
  }
  if (o.motion) {
    in.flags |= proto::inflag::MotionValid;
    in.gyro_x = static_cast<int16_t>(16 * 90 * std::sin(2 * pi * t));  // +-90 deg/s
    in.gyro_y = static_cast<int16_t>(16 * 45 * std::cos(2 * pi * t));
    in.gyro_z = 0;
    in.accel_x = 0;
    in.accel_y = 4096;
    in.accel_z = static_cast<int16_t>(400 * std::sin(pi * t));
  }
  if (o.touch) {
    const double u = std::fmod(t, 2.0) / 2.0;
    if (u < 0.8) {
      in.flags |= proto::inflag::Touch0Active;
      in.touch0_id = static_cast<uint8_t>(static_cast<int>(t / 2.0) & 0x7F);
      in.touch0_x = static_cast<uint16_t>(200 + 1500 * u);
      in.touch0_y = static_cast<uint16_t>(471 + 300 * std::sin(2 * pi * u));
    }
  }
  if (o.mouse) {
    // Tiny circle of radius 3 px: the totals return to the start every 2 s,
    // so the real cursor ends up where it began.
    const double a = 2 * pi * t / 2.0;
    mx = static_cast<int32_t>(std::lround(3 * std::cos(a))) - 3;
    my = static_cast<int32_t>(std::lround(3 * std::sin(a)));
  }
  in.mouse_dx_total = mx;
  in.mouse_dy_total = my;
  if (o.absMouse) {
    in.flags |= proto::inflag::AbsPointerActive;
    in.abs_x = static_cast<uint16_t>(o.absX);
    in.abs_y = static_cast<uint16_t>(o.absY);
  }
  return in;
}

bool parseVideo(const std::string& v, int& w, int& h, int& fps, int& q) {
  if (v == "low") {
    w = 640, h = 360, fps = 30, q = 60;
  } else if (v == "balanced") {
    w = 960, h = 540, fps = 30, q = 65;
  } else if (v == "high") {
    w = 1280, h = 720, fps = 60, q = 70;
  } else if (std::sscanf(v.c_str(), "%dx%d@%d:%d", &w, &h, &fps, &q) != 4) {
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", a.c_str());
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--uri") o.uri = next();
    else if (a == "--host") {
      std::string h = next();
      size_t s = 0;
      while (s <= h.size()) {
        size_t c = h.find(',', s);
        if (c == std::string::npos) c = h.size();
        if (c > s) o.hosts.push_back(h.substr(s, c - s));
        s = c + 1;
      }
    } else if (a == "--port") o.port = static_cast<uint16_t>(std::atoi(next().c_str()));
    else if (a == "--pin") o.pin = next();
    else if (a == "--duration") o.duration = std::atof(next().c_str());
    else if (a == "--rate") o.rate = std::max(1, std::min(250, std::atoi(next().c_str())));
    else if (a == "--script") {
      const std::string s = next();
      o.pad = s.find("pad") != std::string::npos;
      o.mouse = s.find("mouse") != std::string::npos;
      o.absMouse = s.find("abs") != std::string::npos;
      o.motion = s.find("motion") != std::string::npos;
      o.touch = s.find("touch") != std::string::npos;
    } else if (a == "--layout") o.layout = next();
    else if (a == "--client-id") o.clientId = next();
    else if (a == "--device") o.device = next();
    else if (a == "--video") o.video = next();
    else if (a == "--save-jpeg") o.saveJpeg = next();
    else if (a == "--set-pad") o.setPad = next();
    else if (a == "--set-pad-after") o.setPadAfter = std::atof(next().c_str());
    else if (a == "--stop-input-after") o.stopInputAfter = std::atof(next().c_str());
    else if (a == "--pause-input-for") o.pauseInputFor = std::atof(next().c_str());
    else if (a == "--expect-reject") o.expectReject = true;
    else if (a == "--abs-pos") {
      if (std::sscanf(next().c_str(), "%d,%d", &o.absX, &o.absY) != 2) return 2;
    }
    else if (a == "--no-bye") o.sendBye = false;
    else if (a == "--quiet") o.quiet = true;
    else if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      return 2;
    }
  }
  if (!o.uri.empty()) {
    auto p = proto::parsePairingUri(o.uri);
    if (!p) {
      std::fprintf(stderr, "invalid pairing URI\n");
      return 2;
    }
    o.hosts = p->hosts;
    o.port = p->tcpPort;
    o.pin = p->pin;
    std::printf("[phone] URI: server \"%s\", %zu host(s), TCP %u, UDP %u\n", p->name.c_str(),
                p->hosts.size(), p->tcpPort, p->udpPort);
  }
  if (o.hosts.empty() || o.pin.empty()) {
    usage();
    return 2;
  }
  if (o.clientId.empty()) {
    std::mt19937 g{std::random_device{}()};
    char buf[40];
    std::snprintf(buf, sizeof(buf), "fake-%08x-%04x", static_cast<unsigned>(g()), static_cast<unsigned>(g() & 0xFFFF));
    o.clientId = buf;
  }
  net::initialize();

  // --- connect (candidates in order, 1.5 s timeout each) -------------------
  net::Socket tcp;
  uint32_t serverIp = 0;
  for (const auto& h : o.hosts) {
    uint32_t ip;
    if (!net::resolveIpv4(h, ip)) continue;
    net::Socket s = net::Socket::tcp();
    const int64_t t0 = ms();
    if (s.connect(net::Endpoint{ip, o.port}, 1500)) {
      std::printf("[phone] connected to %s:%u in %lld ms\n", h.c_str(), o.port,
                  static_cast<long long>(ms() - t0));
      tcp = std::move(s);
      serverIp = ip;
      break;
    }
    std::printf("[phone] %s:%u: no answer\n", h.c_str(), o.port);
  }
  if (!tcp.valid()) {
    std::fprintf(stderr, "[phone] could not connect\n");
    return 1;
  }
  tcp.setNoDelay(true);

  Json hello;
  hello["type"] = "hello";
  hello["proto"] = 1;
  hello["pin"] = o.pin;
  hello["device"] = o.device;
  hello["client_id"] = o.clientId;
  hello["app"] = "fakephone-1.0";
  hello["layout"] = o.layout;
  sendFrame(tcp, hello);

  // --- wait for welcome -----------------------------------------------------
  proto::FrameDecoder dec;
  Json welcome;
  const int64_t deadline = ms() + 5000;
  bool gotWelcome = false;
  uint8_t rbuf[65536];
  while (!gotWelcome && ms() < deadline) {
    if (tcp.waitReadable(100) <= 0) continue;
    int n = tcp.recv(rbuf, sizeof(rbuf));
    if (n <= 0) {
      std::fprintf(stderr, "[phone] connection closed before welcome\n");
      return o.expectReject ? 0 : 1;
    }
    dec.feed(rbuf, static_cast<size_t>(n));
    std::string body;
    while (!gotWelcome && dec.next(body) == proto::FrameDecoder::Status::Frame) {
      Json m;
      std::string type;
      if (!proto::parseControlMessage(body, m, type)) continue;
      if (type == "reject") {
        std::printf("[phone] REJECTED: %s\n", m.value("reason", std::string("?")).c_str());
        return o.expectReject ? 0 : 1;
      }
      if (type == "welcome") {
        welcome = m;
        gotWelcome = true;
      }
    }
  }
  if (!gotWelcome) {
    std::fprintf(stderr, "[phone] no welcome\n");
    return 1;
  }
  if (o.expectReject) {
    std::printf("[phone] expected a reject but got welcome\n");
    return 1;
  }
  const uint32_t session = welcome.value("session", 0u);
  const uint16_t udpPort = welcome.value("udp_port", uint16_t(proto::kDefaultUdpPort));
  Stats st;
  st.padType = welcome.value("pad", std::string("?"));
  st.player = welcome.value("player", 0);
  std::printf("[phone] welcome: %s\n", welcome.dump().c_str());

  tcp.setNonBlocking(true);
  net::Socket udp = net::Socket::udp();
  udp.bind(net::Endpoint{0, 0});
  udp.setNonBlocking(true);
  udp.setRecvBuffer(2 << 20);
  const net::Endpoint server{serverIp, udpPort};

  int vw = 0, vh = 0, vfps = 0, vq = 0;
  if (!o.video.empty()) {
    if (!parseVideo(o.video, vw, vh, vfps, vq)) {
      std::fprintf(stderr, "bad --video value\n");
      return 2;
    }
    Json vs;
    vs["type"] = "video_start";
    vs["max_w"] = vw;
    vs["max_h"] = vh;
    vs["fps"] = vfps;
    vs["quality"] = vq;
    sendFrame(tcp, vs);
  }

  proto::Reassembler reasm(200);
  uint32_t inSeq = 0, pingSeq = 0;
  const int64_t start = ms();
  const int64_t startUs = nowUs();
  int64_t nextInputUs = startUs;
  int64_t nextPingMs = start + 100, nextTcpPingMs = start + 1000;
  int32_t mx = 0, my = 0;
  bool sentSetPad = false;
  bool closed = false;
  const int64_t intervalUs = 1000000 / o.rate;
  uint8_t pkt[proto::kInputSize];

  while (!closed && ms() - start < static_cast<int64_t>(o.duration * 1000)) {
    const int64_t nowU = nowUs();
    const double t = (nowU - startUs) / 1e6;
    const bool paused = o.stopInputAfter >= 0 && t >= o.stopInputAfter &&
                        t < o.stopInputAfter + o.pauseInputFor;
    if (nowU >= nextInputUs) {
      nextInputUs += intervalUs;
      if (nextInputUs < nowU) nextInputUs = nowU + intervalUs;
      if (!paused) {
        proto::InputPacket in = scriptedState(o, t, mx, my);
        in.session = session;
        in.seq = inSeq++;
        proto::encodeInput(in, pkt, sizeof(pkt));
        udp.sendTo(pkt, sizeof(pkt), server);
        ++st.inputsSent;
      }
    }
    const int64_t nowM = ms();
    if (nowM >= nextPingMs) {
      nextPingMs += o.udpPingMs;
      proto::PingPacket p{session, pingSeq++, static_cast<uint64_t>(nowUs())};
      uint8_t b[proto::kPingSize];
      proto::encodePing(proto::PacketType::Ping, p, b, sizeof(b));
      udp.sendTo(b, sizeof(b), server);
      ++st.pingsSent;
    }
    if (nowM >= nextTcpPingMs) {
      nextTcpPingMs += 1000;
      Json p;
      p["type"] = "ping";
      p["t"] = nowM;
      sendFrame(tcp, p);
    }
    if (!sentSetPad && !o.setPad.empty() && t >= o.setPadAfter) {
      sentSetPad = true;
      Json j;
      j["type"] = "set_pad";
      j["pad"] = o.setPad;
      sendFrame(tcp, j);
      std::printf("[phone] sent set_pad %s\n", o.setPad.c_str());
    }

    // Wait for traffic until the next INPUT is due.
    const int waitMs = static_cast<int>(std::max<int64_t>(0, (nextInputUs - nowUs()) / 1000));
    net::PollItem items[2] = {{tcp.handle(), net::kPollIn, 0}, {udp.handle(), net::kPollIn, 0}};
    net::poll(items, 2, std::min(waitMs, 5));

    // UDP: PONG and VIDEO.
    for (int i = 0; i < 1024; ++i) {
      net::Endpoint from;
      int n = udp.recvFrom(rbuf, sizeof(rbuf), from);
      if (n < 0) break;
      proto::Header h;
      if (!proto::parseHeader(rbuf, static_cast<size_t>(n), h) || h.session != session) continue;
      if (h.rawType == uint8_t(proto::PacketType::Pong)) {
        proto::PingPacket p;
        if (proto::decodePing(rbuf, static_cast<size_t>(n), proto::PacketType::Pong, p)) {
          st.rtts.push_back((nowUs() - static_cast<int64_t>(p.t)) / 1000.0);
          ++st.pongs;
        }
      } else if (h.rawType == uint8_t(proto::PacketType::Video)) {
        ++st.videoPackets;
        proto::VideoFragment f;
        if (!proto::decodeVideoFragment(rbuf, static_cast<size_t>(n), f)) continue;
        proto::CompletedFrame cf;
        if (reasm.push(f, ms(), cf)) {
          ++st.videoFrames;
          st.videoBytes += cf.data.size();
          st.videoW = cf.width;
          st.videoH = cf.height;
          if (!st.firstFrameMs) st.firstFrameMs = ms();
          st.lastFrameMs = ms();
          if (!st.savedJpeg && st.videoFrames >= 3) {
            st.savedJpeg = true;
            DecodedImage img;
            std::string err;
            const bool ok = decodeJpeg(cf.data.data(), cf.data.size(), img, &err);
            std::printf("[phone] video frame %u: %dx%d, %zu bytes, decode %s%s\n", cf.frameId,
                        cf.width, cf.height, cf.data.size(),
                        ok ? "OK" : "FAILED ", ok ? "" : err.c_str());
            if (ok && (img.width != cf.width || img.height != cf.height))
              std::printf("[phone] WARNING: header says %dx%d, JPEG is %dx%d\n", cf.width,
                          cf.height, img.width, img.height);
            if (!o.saveJpeg.empty()) {
              std::ofstream f(o.saveJpeg, std::ios::binary);
              f.write(reinterpret_cast<const char*>(cf.data.data()),
                      static_cast<std::streamsize>(cf.data.size()));
              std::printf("[phone] saved %s\n", o.saveJpeg.c_str());
            }
          }
        }
      }
    }

    // TCP messages.
    for (;;) {
      int n = tcp.recv(rbuf, sizeof(rbuf));
      if (n == 0) {
        std::printf("[phone] server closed the connection\n");
        closed = true;
        break;
      }
      if (n < 0) break;
      dec.feed(rbuf, static_cast<size_t>(n));
    }
    std::string body;
    proto::FrameDecoder::Status fs;
    while ((fs = dec.next(body)) == proto::FrameDecoder::Status::Frame) {
      Json m;
      std::string type;
      if (!proto::parseControlMessage(body, m, type)) continue;
      if (type == "ping") {
        Json p;
        p["type"] = "pong";
        p["t"] = m["t"];
        sendFrame(tcp, p);
      } else if (type == "pong") {
        st.tcpRtt = static_cast<double>(ms() - m.value("t", int64_t(0)));
      } else if (type == "rumble") {
        ++st.rumbleMsgs;
        const int l = m.value("l", 0), s = m.value("s", 0);
        if (l != st.lastRumbleL || s != st.lastRumbleS || !o.quiet)
          std::printf("[phone] t=%.2fs rumble l=%d s=%d\n", t, l, s);
        st.lastRumbleL = l;
        st.lastRumbleS = s;
      } else if (type == "lightbar") {
        ++st.lightbarMsgs;
        std::printf("[phone] lightbar r=%d g=%d b=%d\n", m.value("r", 0), m.value("g", 0),
                    m.value("b", 0));
      } else if (type == "pad") {
        st.padType = m.value("pad", std::string("?"));
        std::printf("[phone] pad is now %s\n", st.padType.c_str());
      } else if (type == "video_info") {
        std::printf("[phone] video_info %s\n", m.dump().c_str());
      } else if (type == "bye") {
        std::printf("[phone] bye: %s\n", m.value("reason", std::string("?")).c_str());
        closed = true;
      } else if (!o.quiet) {
        std::printf("[phone] %s\n", m.dump().c_str());
      }
    }
    if (fs == proto::FrameDecoder::Status::Error) {
      std::printf("[phone] bad frame from server\n");
      closed = true;
    }
  }

  if (!o.video.empty() && !closed) {
    Json j;
    j["type"] = "video_stop";
    sendFrame(tcp, j);
  }
  if (o.sendBye && !closed) {
    Json j;
    j["type"] = "bye";
    sendFrame(tcp, j);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }

  // --- report -------------------------------------------------------------
  const double secs = (ms() - start) / 1000.0;
  std::printf("\n[phone] ===== report (%.1f s, player %d, pad %s) =====\n", secs, st.player,
              st.padType.c_str());
  std::printf("[phone] INPUT sent: %llu (%.0f/s)\n", static_cast<unsigned long long>(st.inputsSent),
              st.inputsSent / secs);
  if (!st.rtts.empty()) {
    std::vector<double> r = st.rtts;
    std::sort(r.begin(), r.end());
    double sum = 0;
    for (double v : r) sum += v;
    auto pct = [&](double p) { return r[std::min(r.size() - 1, static_cast<size_t>(p * r.size()))]; };
    std::printf("[phone] UDP RTT over %zu pings (%llu sent): min %.3f  avg %.3f  p50 %.3f  p95 %.3f  "
                "max %.3f ms\n",
                r.size(), static_cast<unsigned long long>(st.pingsSent), r.front(), sum / r.size(),
                pct(0.5), pct(0.95), r.back());
  } else {
    std::printf("[phone] no PONG received (%llu pings sent)\n",
                static_cast<unsigned long long>(st.pingsSent));
  }
  if (st.tcpRtt >= 0) std::printf("[phone] last TCP ping RTT: %.1f ms\n", st.tcpRtt);
  std::printf("[phone] rumble messages: %llu, lightbar messages: %llu\n",
              static_cast<unsigned long long>(st.rumbleMsgs),
              static_cast<unsigned long long>(st.lightbarMsgs));
  if (!o.video.empty()) {
    const auto& rs = reasm.stats();
    const double span = (st.lastFrameMs - st.firstFrameMs) / 1000.0;
    std::printf("[phone] video: %llu frames %dx%d, %.1f fps, avg %.1f KB/frame, %.2f Mbit/s, "
                "%llu packets, incomplete dropped %llu, late %llu, dup %llu\n",
                static_cast<unsigned long long>(st.videoFrames), st.videoW, st.videoH,
                span > 0 ? (st.videoFrames - 1) / span : 0.0,
                st.videoFrames ? st.videoBytes / 1024.0 / st.videoFrames : 0.0,
                span > 0 ? st.videoBytes * 8.0 / 1e6 / span : 0.0,
                static_cast<unsigned long long>(st.videoPackets),
                static_cast<unsigned long long>(rs.droppedIncomplete),
                static_cast<unsigned long long>(rs.lateFragments),
                static_cast<unsigned long long>(rs.duplicates));
  }
  return 0;
}
