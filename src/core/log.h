// Small thread-safe logger: prints to stderr and keeps a ring buffer that the
// GUI shows.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wp {

enum class LogLevel { Debug = 0, Info, Warn, Error };

struct LogLine {
  int64_t wallMs = 0;  // milliseconds since the Unix epoch
  LogLevel level = LogLevel::Info;
  std::string text;
};

namespace log {

void setMinLevel(LogLevel level);
void setEcho(bool echoToStderr);
void write(LogLevel level, const std::string& text);
// Copies the most recent lines (oldest first). Thread-safe.
std::vector<LogLine> recent(size_t maxLines = 200);
// Increments every time a line is added; lets the UI skip copies.
uint64_t generation();

std::string format(const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

}  // namespace log
}  // namespace wp

#define WP_LOG(level, ...) ::wp::log::write(level, ::wp::log::format(__VA_ARGS__))
#define WP_DEBUG(...) WP_LOG(::wp::LogLevel::Debug, __VA_ARGS__)
#define WP_INFO(...) WP_LOG(::wp::LogLevel::Info, __VA_ARGS__)
#define WP_WARN(...) WP_LOG(::wp::LogLevel::Warn, __VA_ARGS__)
#define WP_ERROR(...) WP_LOG(::wp::LogLevel::Error, __VA_ARGS__)
