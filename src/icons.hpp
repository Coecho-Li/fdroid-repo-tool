#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace frt {

struct IconRequest {
  fs::path apk;
  fs::path out;  // target PNG file, e.g. metadata/<appid>/en-US/icon.png
  bool overwrite = false;  // replace an existing target (used by refresh_icon)
};

struct IconOutcome {
  bool ok = false;
  bool skipped_existing = false;
  fs::path out;
  std::string source;  // path inside the APK (res/...)
  int width = 0;
  int height = 0;
  std::string error;
};

// Extract the launcher icon from one or more APKs and convert it to PNG.
// An existing target file is never overwritten.  Missing Pillow/androguard is
// reported per request instead of throwing.
std::vector<IconOutcome> extract_apk_icons(const std::vector<IconRequest>& requests);

bool python_pil_ready(std::string* detail = nullptr);
// Optional dependency used to rasterize adaptive/VectorDrawable icons.
bool python_cairosvg_ready(std::string* detail = nullptr);

}  // namespace frt
