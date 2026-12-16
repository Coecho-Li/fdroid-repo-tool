#pragma once

#include <string>

#include "model.hpp"

namespace frt::web {

struct WebOptions {
  fs::path config;
  std::string repo;
  fs::path artifacts;
  std::string listen = "127.0.0.1:8080";
};

// Serve the local administrative UI until SIGINT/SIGTERM.  The APK directory
// is scanned once at startup and re-scanned on demand from the home page.
int run_web(const WebOptions& opts);

}  // namespace frt::web
