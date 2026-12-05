#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "core/log.h"
#include "net/socket.h"

int main(int argc, char** argv) {
  wp::net::initialize();
  wp::log::setMinLevel(wp::LogLevel::Warn);
  doctest::Context ctx;
  ctx.applyCommandLine(argc, argv);
  return ctx.run();
}
