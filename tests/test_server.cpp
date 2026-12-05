// Server integration over loopback with in-memory pads: handshake, rejects,
// UDP ping/pong, input to the pad, rumble path, slot reuse by client_id.
#include <doctest/doctest.h>

#include <chrono>
#include <mutex>
#include <thread>

#include "core/clock.h"
#include "core/control.h"
#include "core/protocol.h"
#include "net/socket.h"
#include "server/server.h"

using namespace wp;
using proto::Json;

namespace {

// A pad backend that records the last state and lets the test trigger
// rumble feedback as if a game had uploaded an effect.
struct Probe {
  std::mutex mu;
  PadState last;
  int created = 0;
  int destroyed = 0;
  PadType lastType = PadType::DS4;
  PadFeedback feedback;
};

class ProbePad : public IVirtualPad {
 public:
  ProbePad(Probe& p, PadType t) : p_(p), t_(t) {}
  ~ProbePad() override {
    std::lock_guard<std::mutex> lk(p_.mu);
    ++p_.destroyed;
  }
  PadType type() const override { return t_; }
  std::string deviceName() const override { return "probe"; }
  bool submit(const PadState& s) override {
    std::lock_guard<std::mutex> lk(p_.mu);
    p_.last = s;
    return true;
  }

 private:
  Probe& p_;
  PadType t_;
};

class ProbeBackend : public IPadBackend {
 public:
  explicit ProbeBackend(Probe& p) : p_(p) {}
  BackendInfo probe() override { return BackendInfo{}; }
  std::unique_ptr<IVirtualPad> create(PadType t, int, PadFeedback fb, std::string*) override {
    std::lock_guard<std::mutex> lk(p_.mu);
    ++p_.created;
    p_.lastType = t;
    p_.feedback = fb;
    return std::make_unique<ProbePad>(p_, t);
  }

 private:
  Probe& p_;
};

struct Client {
  net::Socket tcp;
  net::Socket udp;
  proto::FrameDecoder dec;
  net::Endpoint udpServer;

  bool connect(uint16_t port) {
    tcp = net::Socket::tcp();
    if (!tcp.connect(net::Endpoint{0x7F000001u, port}, 1500)) return false;
    tcp.setNoDelay(true);
    udp = net::Socket::udp();
    udp.bind(net::Endpoint{0x7F000001u, 0});
    udp.setNonBlocking(true);
    return true;
  }
  void send(const Json& j) {
    const std::string f = proto::encodeControlFrame(j);
    tcp.send(f.data(), f.size());
  }
  // Waits for a message of `type` (others are skipped). Returns false on
  // timeout or close.
  bool waitFor(const std::string& type, Json& out, int timeoutMs = 2000) {
    const int64_t until = nowMs() + timeoutMs;
    for (;;) {
      std::string body;
      while (dec.next(body) == proto::FrameDecoder::Status::Frame) {
        std::string t;
        Json m;
        if (proto::parseControlMessage(body, m, t) && t == type) {
          out = m;
          return true;
        }
      }
      const int64_t left = until - nowMs();
      if (left <= 0) return false;
      if (tcp.waitReadable(static_cast<int>(left)) <= 0) return false;
      uint8_t buf[4096];
      const int n = tcp.recv(buf, sizeof(buf));
      if (n <= 0) return false;
      dec.feed(buf, static_cast<size_t>(n));
    }
  }
  Json hello(const std::string& pin, const std::string& clientId, const char* layout = "sony") {
    Json h;
    h["type"] = "hello";
    h["proto"] = 1;
    h["pin"] = pin;
    h["device"] = "Test Phone";
    h["client_id"] = clientId;
    h["app"] = "test";
    h["layout"] = layout;
    return h;
  }
};

Config testConfig() {
  Config c;
  c.tcpPort = 0;
  c.udpPort = 0;
  c.discoveryPort = 0;
  c.serverName = "TestPC";
  return c;
}

template <typename F>
bool eventually(F f, int timeoutMs = 2000) {
  const int64_t until = nowMs() + timeoutMs;
  while (nowMs() < until) {
    if (f()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return f();
}

}  // namespace

TEST_CASE("handshake, UDP ping/pong, input, rumble, reconnect") {
  Probe probe;
  Server server(testConfig(), std::make_unique<ProbeBackend>(probe), createNullMouse());
  server.setPin("123456");
  REQUIRE(server.start(nullptr));
  const uint16_t port = server.tcpPort();
  REQUIRE(port != 0);

  SUBCASE("bad PIN is rejected") {
    Client c;
    REQUIRE(c.connect(port));
    c.send(c.hello("000000", "a"));
    Json r;
    REQUIRE(c.waitFor("reject", r));
    CHECK(r["reason"] == "bad_pin");
  }

  SUBCASE("wrong protocol version is rejected") {
    Client c;
    REQUIRE(c.connect(port));
    Json h = c.hello("123456", "a");
    h["proto"] = 2;
    c.send(h);
    Json r;
    REQUIRE(c.waitFor("reject", r));
    CHECK(r["reason"] == "proto");
  }

  SUBCASE("full session") {
    Client c;
    REQUIRE(c.connect(port));
    c.send(c.hello("123456", "client-1", "xbox"));
    Json w;
    REQUIRE(c.waitFor("welcome", w));
    CHECK(w["proto"] == 1);
    CHECK(w["player"] == 1);
    CHECK(w["pad"] == "x360");  // follows the layout hint
    CHECK(w["server"] == "TestPC");
    CHECK(w["features"].is_array());
    CHECK(w["screen"]["w"].get<int>() > 0);
    const uint32_t session = w["session"];
    CHECK(session != 0);
    c.udpServer = net::Endpoint{0x7F000001u, w["udp_port"].get<uint16_t>()};

    // UDP PING -> PONG with the same t.
    proto::PingPacket p{session, 0, 0xABCDEF0123ull};
    uint8_t buf[64];
    proto::encodePing(proto::PacketType::Ping, p, buf, sizeof(buf));
    c.udp.sendTo(buf, proto::kPingSize, c.udpServer);
    REQUIRE(c.udp.waitReadable(1000) == 1);
    net::Endpoint from;
    const int n = c.udp.recvFrom(buf, sizeof(buf), from);
    proto::PingPacket pong;
    REQUIRE(proto::decodePing(buf, static_cast<size_t>(n), proto::PacketType::Pong, pong));
    CHECK(pong.t == p.t);
    CHECK(pong.session == session);

    // A PING with a wrong session gets no answer.
    proto::PingPacket bad{session + 1, 1, 5};
    proto::encodePing(proto::PacketType::Ping, bad, buf, sizeof(buf));
    c.udp.sendTo(buf, proto::kPingSize, c.udpServer);
    CHECK(c.udp.waitReadable(150) == 0);

    // INPUT reaches the pad; an older seq is dropped.
    proto::InputPacket in;
    in.session = session;
    in.seq = 10;
    in.buttons = proto::btn::South;
    in.lx = 1234;
    uint8_t ibuf[proto::kInputSize];
    proto::encodeInput(in, ibuf, sizeof(ibuf));
    c.udp.sendTo(ibuf, sizeof(ibuf), c.udpServer);
    CHECK(eventually([&] {
      std::lock_guard<std::mutex> lk(probe.mu);
      return probe.last.buttons == proto::btn::South && probe.last.lx == 1234;
    }));
    in.seq = 9;
    in.buttons = proto::btn::East;
    proto::encodeInput(in, ibuf, sizeof(ibuf));
    c.udp.sendTo(ibuf, sizeof(ibuf), c.udpServer);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
      std::lock_guard<std::mutex> lk(probe.mu);
      CHECK(probe.last.buttons == proto::btn::South);
    }

    // Stale input -> neutral after 500 ms.
    CHECK(eventually([&] {
      std::lock_guard<std::mutex> lk(probe.mu);
      return probe.last.buttons == 0 && probe.last.lx == 0;
    }, 1500));

    // Rumble from the "game" reaches the phone, and is refreshed while on.
    PadFeedback fb;
    {
      std::lock_guard<std::mutex> lk(probe.mu);
      fb = probe.feedback;
    }
    REQUIRE(fb.rumble);
    fb.rumble(200, 50);
    Json r;
    REQUIRE(c.waitFor("rumble", r));
    CHECK(r["l"] == 200);
    CHECK(r["s"] == 50);
    const int64_t t0 = nowMs();
    REQUIRE(c.waitFor("rumble", r, 1500));  // 500 ms refresh
    CHECK(nowMs() - t0 >= 350);
    CHECK(r["l"] == 200);
    fb.rumble(0, 0);
    REQUIRE(c.waitFor("rumble", r));
    CHECK(r["l"] == 0);

    // set_pad recreates the pad and answers "pad".
    Json sp;
    sp["type"] = "set_pad";
    sp["pad"] = "ds4";
    c.send(sp);
    Json pad;
    REQUIRE(c.waitFor("pad", pad));
    CHECK(pad["pad"] == "ds4");
    {
      std::lock_guard<std::mutex> lk(probe.mu);
      CHECK(probe.lastType == PadType::DS4);
      CHECK(probe.created == 2);
    }

    // TCP ping -> pong with the same t.
    Json ping;
    ping["type"] = "ping";
    ping["t"] = 777;
    c.send(ping);
    Json pg;
    REQUIRE(c.waitFor("pong", pg));
    CHECK(pg["t"] == 777);

    // video_start answers video_info (active or not, depending on display).
    Json vs;
    vs["type"] = "video_start";
    vs["max_w"] = 320;
    vs["max_h"] = 180;
    vs["fps"] = 5;
    vs["quality"] = 50;
    c.send(vs);
    Json vi;
    REQUIRE(c.waitFor("video_info", vi));
    CHECK(vi.contains("active"));
    Json vstop;
    vstop["type"] = "video_stop";
    c.send(vstop);
    REQUIRE(c.waitFor("video_info", vi));
    CHECK(vi["active"] == false);

    // Drop the connection without bye; reconnect with the same client_id
    // within the grace period: same slot, same pad (no new pad created).
    c.tcp.close();
    CHECK(eventually([&] { return !server.snapshot().players[0].connected; }));
    CHECK(server.snapshot().players[0].occupied);
    Client c2;
    REQUIRE(c2.connect(port));
    c2.send(c2.hello("123456", "client-1"));
    Json w2;
    REQUIRE(c2.waitFor("welcome", w2));
    CHECK(w2["player"] == 1);
    CHECK(w2["pad"] == "ds4");
    CHECK(w2["session"].get<uint32_t>() != session);
    {
      std::lock_guard<std::mutex> lk(probe.mu);
      CHECK(probe.created == 2);
    }

    // A second phone gets player 2.
    Client c3;
    REQUIRE(c3.connect(port));
    c3.send(c3.hello("123456", "client-2"));
    Json w3;
    REQUIRE(c3.waitFor("welcome", w3));
    CHECK(w3["player"] == 2);
    CHECK(eventually([&] { return server.snapshot().connectedCount == 2; }));

    // Kick player 2.
    server.kick(2);
    Json bye;
    REQUIRE(c3.waitFor("bye", bye));
    CHECK(bye["reason"] == "kicked");
    CHECK(eventually([&] { return !server.snapshot().players[1].occupied; }));

    // Server shutdown says bye to the remaining phone.
    server.stop();
    REQUIRE(c2.waitFor("bye", bye));
    CHECK(bye["reason"] == "server_shutdown");
  }
  server.stop();
}

TEST_CASE("five phones: the fifth is rejected as full") {
  Probe probe;
  Server server(testConfig(), std::make_unique<ProbeBackend>(probe), createNullMouse());
  server.setPin("654321");
  REQUIRE(server.start(nullptr));
  Client c[5];
  for (int i = 0; i < 5; ++i) {
    REQUIRE(c[i].connect(server.tcpPort()));
    c[i].send(c[i].hello("654321", "phone-" + std::to_string(i)));
    Json m;
    if (i < 4) {
      REQUIRE(c[i].waitFor("welcome", m));
      CHECK(m["player"] == i + 1);
    } else {
      REQUIRE(c[i].waitFor("reject", m));
      CHECK(m["reason"] == "full");
    }
  }
  server.stop();
}

TEST_CASE("discovery probe gets a server reply") {
  Probe probe;
  Config cfg = testConfig();
  cfg.discovery = true;
  Server server(cfg, std::make_unique<ProbeBackend>(probe), createNullMouse());
  REQUIRE(server.start(nullptr));
  REQUIRE(server.discoveryPort() != 0);
  net::Socket u = net::Socket::udp();
  u.bind(net::Endpoint{0x7F000001u, 0});
  u.sendTo("WPDISCOVER/1", 12, net::Endpoint{0x7F000001u, server.discoveryPort()});
  REQUIRE(u.waitReadable(1000) == 1);
  char buf[512];
  net::Endpoint from;
  const int n = u.recvFrom(buf, sizeof(buf) - 1, from);
  REQUIRE(n > 0);
  const auto j = nlohmann::json::parse(std::string(buf, static_cast<size_t>(n)));
  CHECK(j["type"] == "server");
  CHECK(j["proto"] == 1);
  CHECK(j["name"] == "TestPC");
  CHECK(j["tcp"] == server.tcpPort());
  CHECK(j["udp"] == server.udpPort());
  // Anything else is ignored.
  u.sendTo("WPDISCOVER/2", 12, net::Endpoint{0x7F000001u, server.discoveryPort()});
  CHECK(u.waitReadable(150) == 0);
  server.stop();
}
