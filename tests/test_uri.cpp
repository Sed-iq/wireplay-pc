// QR pairing URI build / parse.
#include <doctest/doctest.h>

#include "core/pairing_uri.h"
#include "core/qr.h"
#include "test_util.h"

using namespace wp::proto;

TEST_CASE("QR URI vectors build and parse") {
  const auto v = wptest::loadVectors();
  for (const auto& vec : v["qr"]) {
    const auto& p = vec["parsed"];
    PairingInfo info;
    info.version = p["v"];
    for (const auto& h : p["hosts"]) info.hosts.push_back(h);
    info.tcpPort = p["tcp_port"];
    info.udpPort = p["udp_port"];
    info.pin = p["pin"];
    info.name = p["name"];
    CHECK(buildPairingUri(info) == vec["uri"].get<std::string>());

    auto parsed = parsePairingUri(vec["uri"]);
    REQUIRE(parsed);
    CHECK(parsed->version == info.version);
    CHECK(parsed->hosts == info.hosts);
    CHECK(parsed->tcpPort == info.tcpPort);
    CHECK(parsed->udpPort == info.udpPort);
    CHECK(parsed->pin == info.pin);
    CHECK(parsed->name == info.name);
  }
}

TEST_CASE("URI round trip with awkward names") {
  PairingInfo info;
  info.hosts = {"192.168.1.20"};
  info.pin = "000123";
  for (const std::string name : {"A&B=C", "50% off", "Ünïcödé PC", "a+b", "x,y", "slash/q?"}) {
    info.name = name;
    auto p = parsePairingUri(buildPairingUri(info));
    REQUIRE(p);
    CHECK(p->name == name);
    CHECK(p->pin == "000123");
  }
}

TEST_CASE("URI parser rejects junk and tolerates unknown keys") {
  CHECK_FALSE(parsePairingUri("http://connect?v=1&h=1.2.3.4"));
  CHECK_FALSE(parsePairingUri("wireplay://connect"));
  CHECK_FALSE(parsePairingUri("wireplay://connect?v=1"));            // no hosts
  CHECK_FALSE(parsePairingUri("wireplay://connect?h=1.2.3.4&k=1"));  // no version
  CHECK_FALSE(parsePairingUri("wireplay://connect?v=1&h=1.2.3.4&p=99999"));
  auto p = parsePairingUri("WIREPLAY://connect?v=1&h=10.0.0.4&k=111111&zz=future&p=5000&u=5001");
  REQUIRE(p);
  CHECK(p->tcpPort == 5000);
  CHECK(p->udpPort == 5001);
  CHECK(p->hosts.size() == 1);
}

TEST_CASE("PIN validation") {
  CHECK(isValidPin("000000"));
  CHECK(isValidPin("482913"));
  CHECK_FALSE(isValidPin("48291"));
  CHECK_FALSE(isValidPin("4829134"));
  CHECK_FALSE(isValidPin("48a913"));
}

TEST_CASE("QR matrix is generated for the pairing URI") {
  const auto qr = wp::makeQr("wireplay://connect?v=1&h=192.168.1.20,10.0.0.4&p=47820&u=47821&k=482913&n=DESKTOP-ABC");
  CHECK(qr.size >= 21);
  CHECK((qr.size - 17) % 4 == 0);
  // Finder pattern corner is dark.
  CHECK(qr.at(0, 0));
  CHECK(qr.at(6, 6) == true);
  const std::string art = wp::qrToTerminal(qr, false);
  CHECK(art.find("\xe2\x96\x88") != std::string::npos);
}
