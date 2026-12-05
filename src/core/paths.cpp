#include "core/paths.h"

#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace wp {

std::string pathToUtf8(const fs::path& p) {
#ifdef _WIN32
  const std::wstring w = p.wstring();
  if (w.empty()) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0,
                              nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], n, nullptr,
                      nullptr);
  return out;
#else
  return p.string();
#endif
}

fs::path configDir() {
#ifdef _WIN32
  PWSTR raw = nullptr;
  fs::path base;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)) && raw) {
    base = fs::path(raw);
  } else if (const wchar_t* env = _wgetenv(L"APPDATA")) {
    base = fs::path(env);
  } else {
    base = fs::path(L".");
  }
  if (raw) CoTaskMemFree(raw);
  return base / L"Wireplay";
#else
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) return fs::path(xdg) / "wireplay";
  const char* home = std::getenv("HOME");
  if (!home || !*home) {
    if (const passwd* pw = getpwuid(getuid())) home = pw->pw_dir;
  }
  return fs::path(home ? home : ".") / ".config" / "wireplay";
#endif
}

fs::path defaultConfigPath() { return configDir() / "config.json"; }

fs::path executableDir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH * 4];
  DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
  if (n == 0) return fs::path();
  return fs::path(std::wstring(buf, n)).parent_path();
#else
  std::error_code ec;
  fs::path p = fs::read_symlink("/proc/self/exe", ec);
  if (ec) return fs::path();
  return p.parent_path();
#endif
}

}  // namespace wp
