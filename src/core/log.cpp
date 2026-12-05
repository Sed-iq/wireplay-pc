#include "core/log.h"

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>

namespace wp::log {
namespace {

struct State {
  std::mutex mu;
  std::deque<LogLine> lines;
  LogLevel minLevel = LogLevel::Info;
  bool echo = true;
};

State& state() {
  static State s;
  return s;
}

std::atomic<uint64_t> g_generation{0};

const char* levelTag(LogLevel l) {
  switch (l) {
    case LogLevel::Debug: return "debug";
    case LogLevel::Info: return "info";
    case LogLevel::Warn: return "warn";
    case LogLevel::Error: return "error";
  }
  return "?";
}

}  // namespace

void setMinLevel(LogLevel level) {
  std::lock_guard<std::mutex> lk(state().mu);
  state().minLevel = level;
}

void setEcho(bool echoToStderr) {
  std::lock_guard<std::mutex> lk(state().mu);
  state().echo = echoToStderr;
}

void write(LogLevel level, const std::string& text) {
  auto& s = state();
  const auto now = std::chrono::system_clock::now();
  const int64_t ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
  std::lock_guard<std::mutex> lk(s.mu);
  if (level < s.minLevel) return;
  if (s.echo) {
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    std::fprintf(stderr, "%02d:%02d:%02d.%03d [%s] %s\n", tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                 static_cast<int>(ms % 1000), levelTag(level), text.c_str());
    std::fflush(stderr);
  }
  s.lines.push_back(LogLine{ms, level, text});
  while (s.lines.size() > 500) s.lines.pop_front();
  g_generation.fetch_add(1, std::memory_order_relaxed);
}

std::vector<LogLine> recent(size_t maxLines) {
  auto& s = state();
  std::lock_guard<std::mutex> lk(s.mu);
  size_t n = s.lines.size() < maxLines ? s.lines.size() : maxLines;
  return std::vector<LogLine>(s.lines.end() - static_cast<std::ptrdiff_t>(n), s.lines.end());
}

uint64_t generation() { return g_generation.load(std::memory_order_relaxed); }

std::string format(const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n < 0) return std::string();
  if (static_cast<size_t>(n) < sizeof(buf)) return std::string(buf, static_cast<size_t>(n));
  std::string out(static_cast<size_t>(n) + 1, '\0');
  va_start(ap, fmt);
  std::vsnprintf(&out[0], out.size(), fmt, ap);
  va_end(ap);
  out.resize(static_cast<size_t>(n));
  return out;
}

}  // namespace wp::log
