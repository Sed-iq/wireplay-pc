#pragma once

#include <filesystem>
#include <string>

namespace wp {

// ~/.config/wireplay (XDG_CONFIG_HOME honoured) or %APPDATA%\Wireplay.
std::filesystem::path configDir();
std::filesystem::path defaultConfigPath();
// Directory holding the running executable (empty if unknown).
std::filesystem::path executableDir();
// UTF-8 string of a path on every platform.
std::string pathToUtf8(const std::filesystem::path& p);

}  // namespace wp
