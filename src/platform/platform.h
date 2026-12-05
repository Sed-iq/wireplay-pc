#pragma once

namespace wp {

// Call first thing in main(): XInitThreads() on Linux, per-monitor DPI
// awareness and the 1 ms timer resolution policy on Windows.
void platformEarlyInit();

}  // namespace wp
