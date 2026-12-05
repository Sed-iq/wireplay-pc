// Wireplay PC server entry point: GUI by default, --headless for terminals.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "app/app.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/pairing_uri.h"
#include "net/socket.h"
#include "platform/platform.h"

#ifdef _WIN32
#include <windows.h>
#include <io.h>
#endif

namespace {

void printUsage() {
  std::printf(
      "Wireplay %s - use an Android phone as a game controller over Wi-Fi\n\n"
      "Usage: wireplay [options]\n\n"
      "  --headless            no window: print the QR code in the terminal, log connections\n"
      "  --config PATH         config file (default: %s)\n"
      "  --tcp-port N          control port (default 47820)\n"
      "  --udp-port N          realtime port (default 47821)\n"
      "  --discovery-port N    LAN discovery port (default 47822)\n"
      "  --no-discovery        don't answer LAN discovery\n"
      "  --pin NNNNNN          use a fixed 6-digit PIN instead of a random one\n"
      "  --name NAME           PC name shown on the phone\n"
      "  --pad auto|ds4|x360   virtual pad type (auto follows the phone's layout)\n"
      "  --monitor N           monitor index for video sync / absolute mouse\n"
      "  --no-video --no-mouse --no-rumble --no-motion\n"
      "                        turn a feature off\n"
      "  --null-pads           don't create OS devices for pads (testing)\n"
      "  --null-mouse          don't create OS devices for the mouse (testing)\n"
      "  --plain-qr            QR without ANSI colours\n"
      "  --verbose             debug logging\n"
      "  --version             print the version\n",
      WIREPLAY_VERSION, wp::pathToUtf8(wp::defaultConfigPath()).c_str());
}

bool parsePort(const char* s, uint16_t& out) {
  char* end = nullptr;
  long v = std::strtol(s, &end, 10);
  if (!s[0] || *end || v < 0 || v > 65535) return false;
  out = static_cast<uint16_t>(v);
  return true;
}

#ifdef _WIN32
void attachConsole() {
  if (!AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
  FILE* f = nullptr;
  freopen_s(&f, "CONOUT$", "w", stdout);
  freopen_s(&f, "CONOUT$", "w", stderr);
  freopen_s(&f, "CONIN$", "r", stdin);
  SetConsoleOutputCP(CP_UTF8);
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode = 0;
  if (GetConsoleMode(h, &mode)) SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
#endif

}  // namespace

int main(int argc, char** argv) {
  wp::platformEarlyInit();
  wp::net::initialize();

  wp::AppOptions opts;
  opts.configPath = wp::defaultConfigPath();
  wp::Config cfg;

  // First pass: --config / --headless, so the file loads before overrides.
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--config") && i + 1 < argc) opts.configPath = argv[++i];
    if (!std::strcmp(argv[i], "--headless")) opts.headless = true;
  }
#ifdef _WIN32
  if (opts.headless) attachConsole();
#endif
  wp::loadConfig(opts.configPath, cfg);

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](const char* what) -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", what);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--headless") {
    } else if (a == "--config") {
      ++i;
    } else if (a == "--tcp-port") {
      if (!parsePort(next("--tcp-port"), cfg.tcpPort)) return 2;
    } else if (a == "--udp-port") {
      if (!parsePort(next("--udp-port"), cfg.udpPort)) return 2;
    } else if (a == "--discovery-port") {
      if (!parsePort(next("--discovery-port"), cfg.discoveryPort)) return 2;
    } else if (a == "--no-discovery") {
      cfg.discovery = false;
    } else if (a == "--pin") {
      opts.pin = next("--pin");
      if (!wp::proto::isValidPin(opts.pin)) {
        std::fprintf(stderr, "--pin needs exactly 6 digits\n");
        return 2;
      }
    } else if (a == "--name") {
      cfg.serverName = next("--name");
    } else if (a == "--pad") {
      const std::string p = next("--pad");
      if (p != "auto" && p != "ds4" && p != "x360") {
        std::fprintf(stderr, "--pad must be auto, ds4 or x360\n");
        return 2;
      }
      cfg.defaultPad = p;
    } else if (a == "--monitor") {
      cfg.videoMonitor = std::atoi(next("--monitor"));
    } else if (a == "--no-video") {
      cfg.allowVideo = false;
    } else if (a == "--no-mouse") {
      cfg.allowMouse = false;
    } else if (a == "--no-rumble") {
      cfg.allowRumble = false;
    } else if (a == "--no-motion") {
      cfg.allowMotion = false;
    } else if (a == "--null-pads") {
      opts.nullPads = true;
    } else if (a == "--null-mouse") {
      opts.nullMouse = true;
    } else if (a == "--plain-qr") {
      opts.ansiQr = false;
    } else if (a == "--verbose" || a == "-v") {
      opts.verbose = true;
    } else if (a == "--version") {
      std::printf("wireplay %s\n", WIREPLAY_VERSION);
      return 0;
    } else if (a == "--help" || a == "-h") {
      printUsage();
      return 0;
    } else {
      std::fprintf(stderr, "Unknown option: %s (see --help)\n", a.c_str());
      return 2;
    }
  }
  if (opts.verbose) wp::log::setMinLevel(wp::LogLevel::Debug);

#if defined(WIREPLAY_WITH_GUI)
  if (!opts.headless) return wp::runGui(cfg, opts);
#else
  if (!opts.headless) WP_WARN("Built without the GUI; running headless");
#endif
  return wp::runHeadless(cfg, opts);
}
