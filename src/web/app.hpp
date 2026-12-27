#pragma once

#include "web/controller.hpp"

namespace frt::web {

// Serve the local administrative UI and /api/v1 until SIGINT/SIGTERM.  The
// APK directory is scanned once at startup and re-scanned on demand.
int run_web(const WebOptions& opts);

}  // namespace frt::web
