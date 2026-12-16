#pragma once

#include <string>

#include "config.hpp"
#include "model.hpp"

namespace frt {

struct UiOptions {
  fs::path config;
  std::string repo;
  fs::path artifacts;
};

int run_ui(const UiOptions& opts);

}  // namespace frt
