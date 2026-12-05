#pragma once

#include <filesystem>
#include <string>

#include "core/config.h"

namespace wp {

struct AppOptions {
  bool headless = false;
  bool nullPads = false;
  bool nullMouse = false;
  bool verbose = false;
  bool ansiQr = true;
  std::string pin;  // fixed PIN (testing); empty = random
  std::filesystem::path configPath;
  bool saveConfig = true;  // GUI saves settings changes
};

int runHeadless(Config cfg, const AppOptions& opts);
#if defined(WIREPLAY_WITH_GUI)
int runGui(Config cfg, const AppOptions& opts);
#endif

}  // namespace wp
