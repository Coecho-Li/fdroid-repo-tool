#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct RunOutput {
  int exit_code = -1;
  std::string out;
  std::string err;
  bool started = false;
};

using EnvMap = std::map<std::string, std::string>;

// Captures stdout in out and stderr in err separately.  Helpers that emit
// JSON on stdout must use this: Python libraries love to log warnings on
// stderr, and mixing the streams corrupts the payload.
RunOutput run_capture(const std::vector<std::string>& argv, const fs::path& cwd = {},
                      const EnvMap& env = {});

// Streams merged stdout/stderr to sink (may be empty) and appends to captured.
RunOutput run_stream(const std::vector<std::string>& argv, const fs::path& cwd,
                     const std::function<void(std::string_view)>& sink,
                     const EnvMap& env = {});

std::string display_argv(const std::vector<std::string>& argv);
bool has_command(const std::string& name);

std::string md5_file(const fs::path& p);
std::string sha256_file(const fs::path& p);
std::uint64_t file_size_of(const fs::path& p);

}  // namespace frt
