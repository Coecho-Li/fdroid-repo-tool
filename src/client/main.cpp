#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "client/api.hpp"
#include "client/config.hpp"
#include "client/http.hpp"
#include "client/json_util.hpp"
#include "client/messages.hpp"
#include "client/notify.hpp"
#include "client/render.hpp"
#include "i18n.hpp"

#ifndef FRT_VERSION
#define FRT_VERSION "unknown"
#endif

namespace frt::client {
using frt::Json;
namespace {

enum ExitCode {
  kOk = 0,
  kBlocked = 1,
  kConfirm = 2,
  kConfig = 3,
  kUsage = 4,
  kApi = 5,
  kNetwork = 6,
};

struct Global {
  std::string server;
  std::string config_path;
  std::string lang;
  bool json = false;
  bool notify = true;
  bool no_notify = false;
  bool quiet = false;
  bool non_interactive = false;
  bool show_unchanged = false;
  bool show_unchanged_set = false;
  bool version = false;
  std::string error;
};

struct Parsed {
  std::vector<std::string> pos;
  std::map<std::string, std::vector<std::string>> opts;
  std::string error;

  bool has(const std::string& name) const { return opts.find(name) != opts.end(); }
  std::string get(const std::string& name, const std::string& fallback = {}) const {
    auto it = opts.find(name);
    if (it == opts.end() || it->second.empty()) return fallback;
    return it->second.back();
  }
};

struct PublishOptions {
  bool yes = false;
  bool ack = false;
  bool dry_run = false;
  bool has_typed = false;
  std::string typed;
};

std::string main_usage() { return ctr("c.help.main"); }
std::string info_help() { return ctr("c.help.info"); }
std::string repos_help() { return ctr("c.help.repos"); }
std::string apps_help() { return ctr("c.help.apps"); }
std::string app_help() { return ctr("c.help.app"); }
std::string upload_help() { return ctr("c.help.upload"); }
std::string uploads_help() { return ctr("c.help.uploads"); }
std::string upload_show_help() { return ctr("c.help.upload_show"); }
std::string preview_help() { return ctr("c.help.preview"); }
std::string publish_help() { return ctr("c.help.publish"); }
std::string job_help() { return ctr("c.help.job"); }
std::string metadata_help() { return ctr("c.help.metadata"); }

bool wants_help(const std::vector<std::string>& args) {
  bool literal = false;
  for (const auto& a : args) {
    if (literal) continue;
    if (a == "--") {
      literal = true;
    } else if (a == "-h" || a == "--help") {
      return true;
    }
  }
  return false;
}

std::string trim_ws(std::string s) {
  std::size_t b = 0;
  while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  std::size_t e = s.size();
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::string lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool is_yes(const std::string& s) {
  std::string v = lower_ascii(trim_ws(s));
  return v == "y" || v == "yes";
}

bool read_line(const std::string& prompt, std::string* line) {
  std::cerr << prompt;
  std::cerr.flush();
  if (!std::getline(std::cin, *line)) return false;
  if (!line->empty() && line->back() == '\r') line->pop_back();
  return true;
}

Global prescan(const std::vector<std::string>& argv, std::vector<std::string>* rest) {
  Global g;
  bool literal = false;
  for (std::size_t i = 0; i < argv.size(); ++i) {
    const std::string& a = argv[i];
    if (literal) {
      rest->push_back(a);
      continue;
    }
    if (a == "--") {
      literal = true;
      rest->push_back(a);
      continue;
    }
    auto take_value = [&](const std::string& opt, std::string* out) -> bool {
      if (i + 1 >= argv.size()) {
        g.error = ctrf("c.err.value", opt);
        return false;
      }
      *out = argv[++i];
      return true;
    };
    if (a == "--server" || a == "-s") {
      if (!take_value(a, &g.server)) break;
    } else if (a.rfind("--server=", 0) == 0) {
      g.server = a.substr(9);
    } else if (a == "--config" || a == "-c") {
      if (!take_value(a, &g.config_path)) break;
    } else if (a.rfind("--config=", 0) == 0) {
      g.config_path = a.substr(9);
    } else if (a == "--lang") {
      if (!take_value("--lang", &g.lang)) break;
    } else if (a.rfind("--lang=", 0) == 0) {
      g.lang = a.substr(7);
    } else if (a == "--json") {
      g.json = true;
    } else if (a == "--no-notify") {
      g.no_notify = true;
      g.notify = false;
    } else if (a == "--quiet" || a == "-q") {
      g.quiet = true;
    } else if (a == "--non-interactive" || a == "--script") {
      g.non_interactive = true;
    } else if (a == "--show-unchanged") {
      g.show_unchanged = true;
      g.show_unchanged_set = true;
    } else if (a == "--version" || a == "-V") {
      g.version = true;
    } else {
      rest->push_back(a);
    }
  }
  return g;
}

Parsed parse_args(const std::vector<std::string>& args,
                  const std::map<std::string, bool>& spec) {
  Parsed out;
  bool literal = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (literal) {
      out.pos.push_back(a);
      continue;
    }
    if (a == "--") {
      literal = true;
      continue;
    }
    if (a.size() > 2 && a[0] == '-' && a[1] == '-') {
      std::string name = a;
      bool has_value = false;
      std::string value;
      std::size_t eq = a.find('=');
      if (eq != std::string::npos) {
        name = a.substr(0, eq);
        value = a.substr(eq + 1);
        has_value = true;
      }
      auto it = spec.find(name);
      if (it == spec.end()) {
        out.error = ctrf("c.err.unknown_opt", name);
        return out;
      }
      if (it->second) {
        if (!has_value) {
          if (i + 1 >= args.size()) {
            out.error = ctrf("c.err.value", name);
            return out;
          }
          value = args[++i];
        }
        out.opts[name].push_back(value);
      } else {
        if (has_value) {
          out.error = ctrf("c.err.opt_no_value", name);
          return out;
        }
        out.opts[name].push_back("");
      }
    } else if (a.size() > 1 && a[0] == '-') {
      out.error = ctrf("c.err.unknown_opt", a);
      return out;
    } else {
      out.pos.push_back(a);
    }
  }
  return out;
}

std::string encode_path_segment(const std::string& s) { return url_encode(s); }

void emit_error_json(const ApiError& e, std::ostream& os) {
  Json err = Json::make_object();
  err["code"] = Json::make_string(e.code.empty() ? "error" : e.code);
  err["message"] = Json::make_string(e.message.empty() ? ctr("c.err.request_failed") : e.message);
  if (e.status > 0) err["status"] = Json::make_int(e.status);
  Json root = Json::make_object();
  root["error"] = std::move(err);
  os << root.dump() << "\n";
}

int report_error(const Global& g, const ApiError& e) {
  if (g.json) {
    emit_error_json(e, std::cerr);
  } else {
    if (!e.code.empty()) std::cerr << ctrf("c.err.api_code", e.code, e.message) << "\n";
    else std::cerr << ctrf("c.err.api", e.message) << "\n";
  }
  if (e.transport) return kNetwork;
  if (e.code == "ack_required" || e.code == "confirmation_required") return kConfirm;
  if (e.code == "preview_blocked") return kBlocked;
  return kApi;
}

int usage_error(const Global& g, const std::string& msg) {
  if (g.json) {
    ApiError e;
    e.code = "usage_error";
    e.message = msg;
    emit_error_json(e, std::cerr);
  } else {
    std::cerr << ctrf("c.err.usage", msg) << "\n";
    std::cerr << ctr("c.err.run_help") << "\n";
  }
  return kUsage;
}

void emit_json(const Json& value, std::ostream& out) { out << value.dump() << "\n"; }

bool can_prompt(const Global& g) {
  return !g.non_interactive && ::isatty(STDIN_FILENO) != 0;
}

std::string expand_tilde_path(const std::string& raw) {
  if (raw.size() >= 1 && raw[0] == '~' && (raw.size() == 1 || raw[1] == '/')) {
    const char* home = std::getenv("HOME");
    if (home && *home) return std::string(home) + raw.substr(1);
  }
  return raw;
}

std::vector<std::string> split_tokens(std::string raw) {
  for (char& c : raw) {
    if (c == ',' || c == '\t' || c == '\n' || c == '\r') c = ' ';
  }
  std::vector<std::string> out;
  std::istringstream is(raw);
  std::string tok;
  while (is >> tok) out.push_back(tok);
  return out;
}

constexpr int kInlineWindow = 10;

struct TerminalRaw {
  termios saved{};
  bool active = false;
  TerminalRaw() {
    if (tcgetattr(STDIN_FILENO, &saved) != 0) return;
    termios raw = saved;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG);
    raw.c_iflag &= ~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    active = tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
  }
  ~TerminalRaw() {
    if (active) tcsetattr(STDIN_FILENO, TCSANOW, &saved);
  }
};

struct CursorGuard {
  bool hidden = false;
  explicit CursorGuard(bool h) : hidden(h) {
    if (hidden) std::cerr << "\x1b[?25l";
  }
  ~CursorGuard() {
    if (hidden) std::cerr << "\x1b[?25h";
  }
};

enum class KeyKind { Up, Down, Enter, Backspace, Esc, Cancel, Char, Ignore };

struct KeyEvent {
  KeyKind kind = KeyKind::Cancel;
  char ch = 0;
};

int read_byte() {
  unsigned char b = 0;
  while (true) {
    ssize_t n = ::read(STDIN_FILENO, &b, 1);
    if (n == 1) return b;
    if (n < 0 && errno == EINTR) continue;
    return -1;
  }
}

KeyEvent read_key() {
  int first = read_byte();
  if (first < 0) return {KeyKind::Cancel, 0};
  unsigned char c = static_cast<unsigned char>(first);
  if (c == 0x1b) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    timeval tv{0, 20000};
    if (select(STDIN_FILENO + 1, &fds, nullptr, nullptr, &tv) <= 0) {
      return {KeyKind::Esc, 0};
    }
    int second = read_byte();
    if (second < 0) return {KeyKind::Esc, 0};
    unsigned char b = static_cast<unsigned char>(second);
    if (b == '[' || b == 'O') {
      // Consume the complete CSI/SS3 sequence so leftover bytes cannot leak
      // into the query as text.  A/B (including modified arrows) map to
      // Up/Down; unsupported sequences are ignored instead of canceling.
      unsigned char final = 0;
      bool complete = false;
      for (int i = 0; i < 32; ++i) {
        int next = read_byte();
        if (next < 0) return {KeyKind::Cancel, 0};
        unsigned char ch = static_cast<unsigned char>(next);
        if (ch >= 0x40 && ch <= 0x7e) {
          final = ch;
          complete = true;
          break;
        }
      }
      if (!complete) return {KeyKind::Ignore, 0};
      if (final == 'A') return {KeyKind::Up, 0};
      if (final == 'B') return {KeyKind::Down, 0};
      return {KeyKind::Ignore, 0};
    }
    return {KeyKind::Esc, 0};
  }
  if (c == '\r' || c == '\n') return {KeyKind::Enter, 0};
  if (c == 127 || c == 8) return {KeyKind::Backspace, 0};
  if (c == 3 || c == 4) return {KeyKind::Cancel, 0};
  if (c == 16) return {KeyKind::Up, 0};
  if (c == 14) return {KeyKind::Down, 0};
  if (c >= 32) return {KeyKind::Char, static_cast<char>(c)};
  return {KeyKind::Cancel, 0};
}

bool is_numeric_query(const std::string& q) {
  bool digit = false;
  for (char c : q) {
    if (c >= '0' && c <= '9') digit = true;
    else if (c != ',' && c != ' ' && c != '\t') return false;
  }
  return digit;
}

bool parse_numeric_indices(const std::string& q, std::size_t count,
                           std::vector<int>* out) {
  out->clear();
  std::vector<bool> seen(count, false);
  for (const auto& tok : split_tokens(q)) {
    try {
      std::size_t pos = 0;
      int n = std::stoi(tok, &pos);
      if (pos != tok.size() || n < 1 || n > static_cast<int>(count)) return false;
      if (!seen[static_cast<std::size_t>(n - 1)]) {
        seen[static_cast<std::size_t>(n - 1)] = true;
        out->push_back(n - 1);
      }
    } catch (...) {
      return false;
    }
  }
  return !out->empty();
}

bool contains_ci(const std::string& hay, const std::string& needle) {
  if (needle.empty()) return true;
  if (needle.size() > hay.size()) return false;
  auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
  std::string h;
  std::string n;
  h.reserve(hay.size());
  n.reserve(needle.size());
  for (unsigned char c : hay) h.push_back(lower(c));
  for (unsigned char c : needle) n.push_back(lower(c));
  return h.find(n) != std::string::npos;
}

int codepoint_width(unsigned cp) {
  if (cp == 0 || cp < 32 || (cp >= 0x7f && cp < 0xa0)) return 0;
  if (cp >= 0x1100 &&
      (cp <= 0x115f || cp == 0x2329 || cp == 0x232a ||
       (cp >= 0x2e80 && cp <= 0xa4cf && cp != 0x303f) ||
       (cp >= 0xac00 && cp <= 0xd7a3) || (cp >= 0xf900 && cp <= 0xfaff) ||
       (cp >= 0xfe10 && cp <= 0xfe19) || (cp >= 0xfe30 && cp <= 0xfe6f) ||
       (cp >= 0xff00 && cp <= 0xff60) || (cp >= 0xffe0 && cp <= 0xffe6) ||
       (cp >= 0x1f300 && cp <= 0x1f64f) || (cp >= 0x1f900 && cp <= 0x1f9ff) ||
       (cp >= 0x20000 && cp <= 0x3fffd))) {
    return 2;
  }
  return 1;
}

std::string fit_display(const std::string& s, int max_cols) {
  if (max_cols <= 1) return "";
  int cols = 0;
  std::string out;
  for (std::size_t i = 0; i < s.size();) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t len = 1;
    unsigned cp = c;
    if ((c & 0xe0) == 0xc0 && i + 1 < s.size()) {
      len = 2;
      cp = ((c & 0x1f) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3f);
    } else if ((c & 0xf0) == 0xe0 && i + 2 < s.size()) {
      len = 3;
      cp = ((c & 0x0f) << 12) |
           ((static_cast<unsigned char>(s[i + 1]) & 0x3f) << 6) |
           (static_cast<unsigned char>(s[i + 2]) & 0x3f);
    } else if ((c & 0xf8) == 0xf0 && i + 3 < s.size()) {
      len = 4;
      cp = ((c & 0x07) << 18) |
           ((static_cast<unsigned char>(s[i + 1]) & 0x3f) << 12) |
           ((static_cast<unsigned char>(s[i + 2]) & 0x3f) << 6) |
           (static_cast<unsigned char>(s[i + 3]) & 0x3f);
    }
    int w = codepoint_width(cp);
    if (cols + w > max_cols - 1) {
      out += "…";
      break;
    }
    out.append(s, i, len);
    cols += w;
    i += len;
  }
  return out;
}

int terminal_columns() {
  winsize ws{};
  if (ioctl(STDERR_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 20) return ws.ws_col;
  return 80;
}

// Returns 0 on selection, 1 on cancel, -1 when raw terminal mode is not
// available (the caller then falls back to the numbered line prompt).
int inline_select(const std::string& title, const std::vector<std::string>& labels,
                  bool multi, std::vector<int>* chosen_out) {
  if (labels.empty() || !::isatty(STDIN_FILENO)) return -1;
  TerminalRaw raw;
  if (!raw.active) return -1;
  CursorGuard cursor_guard(true);

  const int width = terminal_columns();
  const int total_lines = 4 + kInlineWindow;
  std::vector<bool> marked(labels.size(), false);
  std::vector<int> filtered;
  std::string query;
  int cursor = 0;
  int scroll = 0;
  bool printed = false;

  auto draw = [&]() {
    filtered.clear();
    const bool numeric = is_numeric_query(query);
    for (std::size_t i = 0; i < labels.size(); ++i) {
      if (numeric || query.empty() || contains_ci(labels[i], query)) {
        filtered.push_back(static_cast<int>(i));
      }
    }
    if (filtered.empty()) {
      cursor = 0;
    } else {
      if (cursor < 0) cursor = 0;
      if (cursor >= static_cast<int>(filtered.size())) {
        cursor = static_cast<int>(filtered.size()) - 1;
      }
    }
    if (cursor < scroll) scroll = cursor;
    if (cursor >= scroll + kInlineWindow) scroll = cursor - kInlineWindow + 1;
    const int max_scroll = std::max(0, static_cast<int>(filtered.size()) - kInlineWindow);
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll < 0) scroll = 0;

    std::vector<std::string> lines;
    lines.reserve(static_cast<std::size_t>(total_lines));
    lines.push_back("\x1b[1m" + fit_display(title, width) + "\x1b[0m");
    const std::string hint =
        multi ? ctr("c.prompt.hint_multi") : ctr("c.prompt.hint_single");
    lines.push_back("\x1b[2m" + fit_display(hint, width) + "\x1b[0m");
    std::string status;
    int selected_count = 0;
    if (multi) {
      for (bool b : marked) {
        if (b) ++selected_count;
      }
    }
    if (query.empty()) {
      if (multi) {
        status = ctrf("c.prompt.selected_count", selected_count, labels.size());
      } else {
        status = ctrf("c.prompt.total_count", labels.size());
      }
    } else if (is_numeric_query(query)) {
      status = ctrf("c.prompt.query_number", query);
      if (multi) {
        status += " · " + ctrf("c.prompt.selected_count", selected_count, labels.size());
      }
    } else {
      status = ctrf("c.prompt.query_filter", query);
      if (multi) {
        status += " · " + ctrf("c.prompt.selected_count", selected_count, labels.size());
      }
    }
    lines.push_back(fit_display(status, width));
    for (int row = 0; row < kInlineWindow; ++row) {
      const int fi = scroll + row;
      if (fi >= static_cast<int>(filtered.size())) {
        if (fi == 0 && filtered.empty() && !query.empty()) {
          lines.push_back(fit_display(ctr("c.prompt.no_match"), width));
        } else {
          lines.push_back("");
        }
        continue;
      }
      const int idx = filtered[static_cast<std::size_t>(fi)];
      std::string line = (fi == cursor) ? "> " : "  ";
      if (multi) line += marked[static_cast<std::size_t>(idx)] ? "[x] " : "[ ] ";
      line += std::to_string(idx + 1) + ") " + labels[static_cast<std::size_t>(idx)];
      line = fit_display(line, width);
      if (fi == cursor) line = "\x1b[36m" + line + "\x1b[0m";
      lines.push_back(std::move(line));
    }
    std::string footer;
    if (filtered.empty()) {
      footer = ctr("c.prompt.no_match");
    } else {
      const int lo = scroll + 1;
      const int hi = std::min(static_cast<int>(filtered.size()), scroll + kInlineWindow);
      footer = ctrf("c.prompt.window", lo, hi, filtered.size());
    }
    lines.push_back("\x1b[2m" + fit_display(footer, width) + "\x1b[0m");

    if (printed) std::cerr << "\x1b[" << total_lines << "A";
    for (const auto& line : lines) std::cerr << "\r\x1b[2K" << line << "\n";
    printed = true;
    std::cerr.flush();
  };

  auto clear_menu = [&]() {
    if (!printed) return;
    std::cerr << "\x1b[" << total_lines << "A";
    for (int i = 0; i < total_lines; ++i) {
      std::cerr << "\r\x1b[2K";
      if (i + 1 < total_lines) std::cerr << "\n";
    }
    std::cerr << "\x1b[" << (total_lines - 1) << "A";
    printed = false;
    std::cerr.flush();
  };

  auto finish = [&](int rc, const std::vector<int>& chosen) -> int {
    clear_menu();
    if (rc == 0 && !chosen.empty()) {
      std::string text;
      for (std::size_t i = 0; i < chosen.size(); ++i) {
        if (i) text += ", ";
        text += labels[static_cast<std::size_t>(chosen[i])];
      }
      std::cerr << fit_display(ctrf("c.prompt.selected", text), width) << "\n";
      std::cerr.flush();
    }
    return rc;
  };

  draw();
  while (true) {
    KeyEvent key = read_key();
    if (key.kind == KeyKind::Ignore) continue;
    if (key.kind == KeyKind::Cancel) return finish(1, {});
    if (key.kind == KeyKind::Esc) {
      if (!query.empty()) {
        query.clear();
        cursor = 0;
        scroll = 0;
        draw();
        continue;
      }
      return finish(1, {});
    }
    if (key.kind == KeyKind::Up) {
      if (!filtered.empty()) {
        cursor = (cursor - 1 + static_cast<int>(filtered.size())) %
                 static_cast<int>(filtered.size());
        draw();
      }
      continue;
    }
    if (key.kind == KeyKind::Down) {
      if (!filtered.empty()) {
        cursor = (cursor + 1) % static_cast<int>(filtered.size());
        draw();
      }
      continue;
    }
    if (key.kind == KeyKind::Backspace) {
      if (!query.empty()) {
        while (!query.empty()) {
          const unsigned char last = static_cast<unsigned char>(query.back());
          query.pop_back();
          if ((last & 0xc0) != 0x80) break;
        }
        cursor = 0;
        scroll = 0;
        draw();
      }
      continue;
    }
    if (key.kind == KeyKind::Char) {
      if (multi && key.ch == ' ') {
        if (!filtered.empty()) {
          const int idx = filtered[static_cast<std::size_t>(cursor)];
          marked[static_cast<std::size_t>(idx)] =
              !marked[static_cast<std::size_t>(idx)];
          draw();
        }
        continue;
      }
      if (static_cast<unsigned char>(key.ch) >= 32) {
        query.push_back(key.ch);
        cursor = 0;
        scroll = 0;
        draw();
      }
      continue;
    }
    if (key.kind == KeyKind::Enter) {
      if (!query.empty() && is_numeric_query(query)) {
        std::vector<int> nums;
        if (parse_numeric_indices(query, labels.size(), &nums) &&
            (multi || nums.size() == 1)) {
          *chosen_out = std::move(nums);
          return finish(0, *chosen_out);
        }
        std::cerr << "\a";
        continue;
      }
      if (filtered.empty()) {
        std::cerr << "\a";
        continue;
      }
      if (!multi) {
        *chosen_out = {filtered[static_cast<std::size_t>(cursor)]};
        return finish(0, *chosen_out);
      }
      chosen_out->clear();
      for (std::size_t i = 0; i < labels.size(); ++i) {
        if (marked[i]) chosen_out->push_back(static_cast<int>(i));
      }
      if (chosen_out->empty()) {
        chosen_out->push_back(filtered[static_cast<std::size_t>(cursor)]);
      }
      return finish(0, *chosen_out);
    }
  }
}

bool prompt_choice_numbered(const Global& g, const std::string& title,
                            const std::vector<std::string>& labels, int* out) {
  (void)g;
  if (labels.empty()) {
    std::cerr << ctr("c.prompt.no_choices") << "\n";
    return false;
  }
  std::cerr << "\n" << title << "\n";
  for (std::size_t i = 0; i < labels.size(); ++i) {
    std::cerr << "  " << (i + 1) << ") " << labels[i] << "\n";
  }
  while (true) {
    std::string line;
    if (!read_line(ctr("c.prompt.select") + " [1-" + std::to_string(labels.size()) + "]: ",
                   &line)) {
      std::cerr << "\n";
      return false;
    }
    std::string v = trim_ws(line);
    if (v == "q" || v == "Q") return false;
    try {
      std::size_t pos = 0;
      int n = std::stoi(v, &pos);
      if (pos == v.size() && n >= 1 && n <= static_cast<int>(labels.size())) {
        *out = n - 1;
        return true;
      }
    } catch (...) {
    }
    std::cerr << ctr("c.prompt.invalid") << "\n";
  }
}

bool prompt_multi_choice_numbered(const Global& g, const std::string& title,
                                  const std::vector<std::string>& labels,
                                  std::vector<int>* out) {
  (void)g;
  if (labels.empty()) {
    std::cerr << ctr("c.prompt.no_choices") << "\n";
    return false;
  }
  std::cerr << "\n" << title << "\n";
  for (std::size_t i = 0; i < labels.size(); ++i) {
    std::cerr << "  " << (i + 1) << ") " << labels[i] << "\n";
  }
  while (true) {
    std::string line;
    if (!read_line(ctr("c.prompt.multi") + ": ", &line)) {
      std::cerr << "\n";
      return false;
    }
    std::string v = trim_ws(line);
    if (v.empty() || v == "q" || v == "Q") return false;
    out->clear();
    std::vector<bool> seen(labels.size(), false);
    bool bad = false;
    if (v == "all" || v == "*") {
      for (std::size_t i = 0; i < labels.size(); ++i) out->push_back(static_cast<int>(i));
      return true;
    }
    for (const auto& tok : split_tokens(v)) {
      try {
        std::size_t pos = 0;
        int n = std::stoi(tok, &pos);
        if (pos != tok.size() || n < 1 || n > static_cast<int>(labels.size())) {
          bad = true;
          break;
        }
        if (!seen[static_cast<std::size_t>(n - 1)]) {
          seen[static_cast<std::size_t>(n - 1)] = true;
          out->push_back(n - 1);
        }
      } catch (...) {
        bad = true;
        break;
      }
    }
    if (!bad && !out->empty()) return true;
    std::cerr << ctr("c.prompt.invalid") << "\n";
  }
}

bool prompt_choice(const Global& g, const std::string& title,
                   const std::vector<std::string>& labels, int* out) {
  if (labels.empty()) {
    std::cerr << ctr("c.prompt.no_choices") << "\n";
    return false;
  }
  std::vector<int> chosen;
  const int rc = inline_select(title, labels, false, &chosen);
  if (rc == 0 && !chosen.empty()) {
    *out = chosen.front();
    return true;
  }
  if (rc == 1) return false;
  return prompt_choice_numbered(g, title, labels, out);
}

bool prompt_multi_choice(const Global& g, const std::string& title,
                         const std::vector<std::string>& labels, std::vector<int>* out) {
  if (labels.empty()) {
    std::cerr << ctr("c.prompt.no_choices") << "\n";
    return false;
  }
  std::vector<int> chosen;
  const int rc = inline_select(title, labels, true, &chosen);
  if (rc == 0 && !chosen.empty()) {
    *out = std::move(chosen);
    return true;
  }
  if (rc == 1) return false;
  return prompt_multi_choice_numbered(g, title, labels, out);
}

bool prompt_text(const std::string& label, const std::string& fallback, std::string* out) {
  std::string shown = label;
  if (!fallback.empty()) shown += " [" + fallback + "]";
  shown += ": ";
  std::string line;
  if (!read_line(shown, &line)) {
    std::cerr << "\n";
    return false;
  }
  line = trim_ws(line);
  *out = line.empty() ? fallback : line;
  return true;
}

bool prompt_file_paths(std::vector<std::string>* paths) {
  std::string raw;
  if (!prompt_text(ctr("c.prompt.files"), "", &raw) || raw.empty()) return false;
  for (const auto& tok : split_tokens(raw)) paths->push_back(expand_tilde_path(tok));
  return !paths->empty();
}

JobWaitOptions wait_options(const Global& g) {
  JobWaitOptions o;
  o.quiet = g.quiet || g.json;
  o.progress_on_tty = !o.quiet;
  o.stream_log = !o.quiet;
  o.log = &std::cerr;
  return o;
}

struct UploadLimits {
  std::uint64_t max_bytes = 256ULL * 1024 * 1024;
  std::uint64_t max_files = 64;
};

UploadLimits fetch_upload_limits(const Api& api) {
  UploadLimits limits;
  Json info;
  ApiError err;
  if (api.get("/api/v1/info", &info, &err)) {
    if (const Json* lim = info.find("limits"); lim && lim->is_object()) {
      limits.max_bytes = juint(*lim, "max_upload_bytes", limits.max_bytes);
      limits.max_files = juint(*lim, "max_files", limits.max_files);
    }
  }
  return limits;
}

bool prepare_upload_files(const std::vector<std::string>& paths, const UploadLimits& limits,
                          std::vector<UploadFile>* out, std::string* err) {
  if (paths.empty()) {
    *err = ctr("c.err.no_files");
    return false;
  }
  if (paths.size() > limits.max_files) {
    *err = ctrf("c.err.too_many_files", limits.max_files);
    return false;
  }
  std::uint64_t total_bytes = 0;
  for (const auto& raw : paths) {
    std::filesystem::path p(raw);
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) {
      *err = ctrf("c.err.file_not_found", raw);
      return false;
    }
    if (std::filesystem::is_directory(p, ec)) {
      *err = ctrf("c.err.file_directory", raw);
      return false;
    }
    if (!std::filesystem::is_regular_file(p, ec)) {
      *err = ctrf("c.err.file_regular", raw);
      return false;
    }
    std::uint64_t size = std::filesystem::file_size(p, ec);
    if (ec) {
      *err = ctrf("c.err.file_size", raw, ec.message());
      return false;
    }
    UploadFile f;
    f.path = p.string();
    f.filename = p.filename().string();
    f.size = size;
    if (f.filename.empty()) {
      *err = ctrf("c.err.file_name", raw);
      return false;
    }
    total_bytes += size;
    out->push_back(std::move(f));
  }
  if (total_bytes > limits.max_bytes) {
    *err = ctrf("c.err.upload_too_large", human_bytes(limits.max_bytes));
    return false;
  }
  return true;
}

bool upload_files(const Api& api, const Global& g, const std::vector<UploadFile>& files,
                  Json* response, ApiError* err) {
  std::uint64_t total_bytes = 0;
  for (const auto& f : files) total_bytes += f.size;
  if (!g.json && !g.quiet) {
    std::cerr << ctrf("c.progress.uploading_files", files.size(), human_bytes(total_bytes))
              << "\n";
  }
  bool show_progress = !g.quiet && !g.json && ::isatty(STDERR_FILENO);
  int last_pct = -1;
  auto progress = [&](std::uint64_t sent, std::uint64_t total) {
    if (!show_progress || total == 0) return;
    int pct = static_cast<int>((sent * 100) / total);
    if (pct == last_pct) return;
    last_pct = pct;
    std::cerr << "\r" << ctrf("c.progress.uploading", std::to_string(pct) + "%");
    std::cerr.flush();
  };
  bool ok = api.post_multipart("/api/v1/uploads", {}, files, response, err, progress);
  if (show_progress && last_pct >= 0) std::cerr << "\r\033[K";
  return ok;
}

bool do_upload_and_wait(const Api& api, const Global& g, const std::vector<UploadFile>& files,
                        std::string* upload_id_out, Json* job_out, Json* detail_out,
                        ApiError* err) {
  Json response;
  if (!upload_files(api, g, files, &response, err)) return false;
  std::string upload_id = jstr(response, "upload_id");
  std::string job_id = jstr(response, "job_id");
  if (upload_id.empty() || job_id.empty()) {
    err->code = "invalid_response";
    err->message = ctr("c.err.invalid_upload_response");
    return false;
  }
  *upload_id_out = upload_id;
  if (!g.json && !g.quiet) {
    std::cerr << ctrf("c.progress.upload_started", upload_id) << "\n";
  }
  JobWaitOptions wo = wait_options(g);
  if (!wait_job(api, job_id, wo, job_out, err)) return false;
  if (!api.get("/api/v1/uploads/" + encode_path_segment(upload_id), detail_out, err)) {
    return false;
  }
  return true;
}

bool create_preview_from_upload(const Api& api, const std::string& upload_id,
                                const std::vector<std::string>& appids, Json* out,
                                ApiError* err) {
  Json body = Json::make_object();
  if (!appids.empty()) {
    Json arr = Json::make_array();
    for (const auto& id : appids) arr.push_back(Json::make_string(id));
    body["appids"] = std::move(arr);
  }
  return api.post("/api/v1/uploads/" + encode_path_segment(upload_id) + "/previews", body, out,
                  err);
}

bool create_preview_for_app(const Api& api, const std::string& appid, long long version_code,
                            Json* out, ApiError* err) {
  Json body = Json::make_object();
  if (version_code > 0) body["version_code"] = Json::make_int(version_code);
  return api.post("/api/v1/apps/" + encode_path_segment(appid) + "/previews", body, out, err);
}

std::vector<std::string> parse_appids(const std::string& raw) {
  std::vector<std::string> out;
  for (const auto& tok : split_tokens(raw)) {
    if (!tok.empty()) out.push_back(tok);
  }
  return out;
}

bool parse_version_code(const std::string& raw, bool allow_zero, long long* out) {
  if (raw.empty()) return false;
  errno = 0;
  char* end = nullptr;
  long long v = std::strtoll(raw.c_str(), &end, 10);
  if (errno != 0 || end == nullptr || *end != '\0') return false;
  if (allow_zero ? (v < 0) : (v <= 0)) return false;
  if (out) *out = v;
  return true;
}

int stop_preview_gate(const Global& g, const Json& preview, int exit_code,
                      const std::string& code, const std::string& message) {
  if (g.json) {
    emit_json(preview, std::cout);
    ApiError e;
    e.code = code;
    e.message = message;
    emit_error_json(e, std::cerr);
  } else {
    std::cerr << ctrf("c.err.api", message) << "\n";
  }
  return exit_code;
}

int run_publish_flow(const Api& api, const Global& g, const Json& preview,
                     const PublishOptions& opts) {
  const bool blocked = jbool(preview, "blocked");
  if (g.json) {
    if (blocked) {
      return stop_preview_gate(g, preview, kBlocked, "preview_blocked",
                               ctr("c.err.preview_blocked"));
    }
    if (opts.dry_run) {
      emit_json(preview, std::cout);
      return kOk;
    }
  } else {
    print_preview(preview, g.show_unchanged, std::cout);
    if (blocked) {
      std::cerr << ctrf("c.err.api", ctr("c.err.preview_blocked")) << "\n";
      return kBlocked;
    }
    if (opts.dry_run) return kOk;
  }

  const std::string appid = jstr(preview, "appid");
  const std::string target_text = appid.empty() ? "(" + ctr("c.unknown") + ")" : appid;
  const std::string confirm_text = jstr(preview, "confirm_text", appid);
  const bool interactive = !g.non_interactive && ::isatty(STDIN_FILENO) != 0;

  bool ack = opts.ack;
  if (jbool(preview, "needs_ack") && !ack) {
    if (interactive) {
      std::string answer;
      if (!read_line(ctr("c.confirm.ack_prompt"), &answer) || !is_yes(answer)) {
        return stop_preview_gate(g, preview, kConfirm, "confirmation_required",
                                 ctr("c.err.publish_canceled_ack"));
      }
      ack = true;
    } else {
      return stop_preview_gate(g, preview, kConfirm, "ack_required",
                               ctr("c.err.ack_required"));
    }
  }

  std::string typed = opts.has_typed ? opts.typed : "";
  if (jbool(preview, "replace")) {
    if (!opts.has_typed && interactive) {
      std::string answer;
      if (!read_line(ctrf("c.confirm.replace_prompt", confirm_text), &answer)) {
        return stop_preview_gate(g, preview, kConfirm, "confirmation_required",
                                 ctr("c.err.replace_canceled"));
      }
      typed = trim_ws(answer);
    }
    if (typed != confirm_text) {
      std::string msg = typed.empty() ? ctrf("c.err.replace_hint", confirm_text, confirm_text)
                                      : ctrf("c.err.replace_mismatch", confirm_text);
      return stop_preview_gate(g, preview, kConfirm, "confirmation_required", msg);
    }
  }

  if (!opts.yes) {
    if (interactive) {
      std::string answer;
      if (!read_line(ctrf("c.confirm.publish_prompt", target_text), &answer) ||
          !is_yes(answer)) {
        return stop_preview_gate(g, preview, kConfirm, "confirmation_required",
                                 ctr("c.err.publish_canceled"));
      }
    } else {
      return stop_preview_gate(g, preview, kConfirm, "confirmation_required",
                               ctr("c.err.yes_required"));
    }
  }

  Json body = Json::make_object();
  body["ack"] = Json::make_bool(ack);
  if (opts.has_typed || !typed.empty()) body["typed"] = Json::make_string(typed);
  const std::string preview_id = jstr(preview, "id");
  Json pub;
  ApiError err;
  if (!api.post("/api/v1/previews/" + encode_path_segment(preview_id) + "/publish", body, &pub,
                &err)) {
    return report_error(g, err);
  }
  const std::string job_id = jstr(pub, "job_id");
  if (job_id.empty()) {
    ApiError e;
    e.code = "invalid_response";
    e.message = ctr("c.err.invalid_publish_response");
    return report_error(g, e);
  }
  if (!g.json && !g.quiet) std::cerr << ctr("c.progress.publishing") << "\n";
  Json job;
  JobWaitOptions wo = wait_options(g);
  if (!wait_job(api, job_id, wo, &job, &err)) {
    if (g.notify) {
      desktop_notify(ctr("c.notify.publish_failed"), target_text + ": " + err.message, true);
    }
    return report_error(g, err);
  }
  if (g.notify) {
    desktop_notify(ctr("c.notify.publish_complete"),
                   ctrf("c.notify.publish_complete_body", target_text), false);
  }
  Json result = Json::make_object();
  result["preview_id"] = Json::make_string(preview_id);
  result["upload_id"] = Json::make_string(jstr(pub, "upload_id", jstr(preview, "upload_id")));
  result["appid"] = Json::make_string(appid);
  result["job"] = job;
  if (g.json) {
    emit_json(result, std::cout);
  } else {
    std::cout << ctrf("c.progress.published", target_text) << "\n";
    print_job(job, false, std::cout);
  }
  return kOk;
}

bool choose_upload(const Api& api, const Global& g, std::string* id, int* rc) {
  Json root;
  ApiError err;
  if (!api.get("/api/v1/uploads", &root, &err)) {
    *rc = report_error(g, err);
    return false;
  }
  const Json* uploads = root.find("uploads");
  std::vector<std::string> ids;
  std::vector<std::string> labels;
  if (uploads && uploads->is_array()) {
    for (const auto& u : uploads->items()) {
      std::string uid = jstr(u, "id");
      ids.push_back(uid);
      labels.push_back(uid + "  " + status_label(jstr(u, "status")) + "  " +
                      jstr(u, "created_at") + "  " + std::to_string(jint(u, "apks")) + " apk");
    }
  }
  if (ids.empty()) {
    std::cerr << ctr("c.uploads.none") << "\n";
    *rc = kConfirm;
    return false;
  }
  int sel = 0;
  if (!prompt_choice(g, ctr("c.prompt.choose_upload_title"), labels, &sel)) {
    *rc = kConfirm;
    return false;
  }
  *id = ids[static_cast<std::size_t>(sel)];
  return true;
}

bool choose_preview(const Api& api, const Global& g, std::string* id, int* rc) {
  Json root;
  ApiError err;
  if (!api.get("/api/v1/previews", &root, &err)) {
    *rc = report_error(g, err);
    return false;
  }
  const Json* previews = root.find("previews");
  std::vector<std::string> ids;
  std::vector<std::string> labels;
  if (previews && previews->is_array()) {
    for (const auto& p : previews->items()) {
      std::string pid = jstr(p, "id");
      ids.push_back(pid);
      std::string state = jbool(p, "blocked") ? ctr("c.preview.status_blocked")
                                              : ctr("c.preview.status_ready");
      labels.push_back(pid + "  " + jstr(p, "appid", "-") + "  " + state + "  " +
                       jstr(p, "created_at"));
    }
  }
  if (ids.empty()) {
    std::cerr << ctr("c.preview.none") << "\n";
    *rc = kConfirm;
    return false;
  }
  int sel = 0;
  if (!prompt_choice(g, ctr("c.prompt.choose_preview_title"), labels, &sel)) {
    *rc = kConfirm;
    return false;
  }
  *id = ids[static_cast<std::size_t>(sel)];
  return true;
}

bool choose_job(const Api& api, const Global& g, std::string* id, int* rc) {
  Json root;
  ApiError err;
  if (!api.get("/api/v1/jobs", &root, &err)) {
    *rc = report_error(g, err);
    return false;
  }
  const Json* jobs = root.find("jobs");
  std::vector<std::string> ids;
  std::vector<std::string> labels;
  if (jobs && jobs->is_array()) {
    for (const auto& j : jobs->items()) {
      std::string jid = jstr(j, "id");
      ids.push_back(jid);
      labels.push_back(jid + "  " + job_kind_label(jstr(j, "kind")) + "  " +
                      job_state_label(jstr(j, "state")) + "  " + jstr(j, "created_at"));
    }
  }
  if (ids.empty()) {
    std::cerr << ctr("c.jobs.none") << "\n";
    *rc = kConfirm;
    return false;
  }
  int sel = 0;
  if (!prompt_choice(g, ctr("c.prompt.choose_job_title"), labels, &sel)) {
    *rc = kConfirm;
    return false;
  }
  *id = ids[static_cast<std::size_t>(sel)];
  return true;
}

bool choose_app(const Api& api, const Global& g, std::string* id, int* rc) {
  Json root;
  ApiError err;
  if (!api.get("/api/v1/apps", &root, &err)) {
    *rc = report_error(g, err);
    return false;
  }
  const Json* apps = root.find("apps");
  std::vector<std::string> ids;
  std::vector<std::string> labels;
  if (apps && apps->is_array()) {
    for (const auto& a : apps->items()) {
      std::string aid = jstr(a, "appid");
      ids.push_back(aid);
      labels.push_back(aid + "  " + jstr(a, "version_name", "-") + "  " +
                      set_status_label(jstr(a, "status")) + "  " + jstr(a, "name"));
    }
  }
  if (ids.empty()) {
    std::cerr << ctr("c.apps.none") << "\n";
    *rc = kConfirm;
    return false;
  }
  int sel = 0;
  if (!prompt_choice(g, ctr("c.prompt.choose_app_title"), labels, &sel)) {
    *rc = kConfirm;
    return false;
  }
  *id = ids[static_cast<std::size_t>(sel)];
  return true;
}

int prompt_upload_appids(const Api& api, const Global& g, const std::string& upload_id,
                         std::vector<std::string>* appids) {
  if (!appids->empty() || !can_prompt(g)) return kOk;
  Json detail;
  ApiError err;
  if (!api.get("/api/v1/uploads/" + encode_path_segment(upload_id), &detail, &err)) {
    return report_error(g, err);
  }
  const Json* apks = detail.find("apks");
  std::vector<std::string> ids;
  std::vector<std::string> labels;
  if (apks && apks->is_array()) {
    for (const auto& a : apks->items()) {
      ids.push_back(jstr(a, "appid"));
      labels.push_back(jstr(a, "appid") + "  " + jstr(a, "version_name", "-") + "  " +
                       jstr(a, "version_code") + "  " + jstr(a, "filename"));
    }
  }
  if (ids.size() <= 1) return kOk;
  std::vector<int> chosen;
  if (!prompt_multi_choice(g, ctr("c.prompt.choose_upload_apps_title"), labels, &chosen)) {
    return kConfirm;
  }
  for (int idx : chosen) {
    if (idx >= 0 && idx < static_cast<int>(ids.size())) appids->push_back(ids[idx]);
  }
  return kOk;
}

int cmd_info(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << info_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (!pa.pos.empty()) return usage_error(g, ctr("c.err.info_args"));
  Json info;
  ApiError err;
  if (!api.get("/api/v1/info", &info, &err)) return report_error(g, err);
  if (g.json) emit_json(info, std::cout);
  else print_info(info, std::cout);
  return kOk;
}

int cmd_repos(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << repos_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (!pa.pos.empty()) return usage_error(g, ctr("c.err.repos_args"));
  Json root;
  ApiError err;
  if (!api.get("/api/v1/repos", &root, &err)) return report_error(g, err);
  if (g.json) emit_json(root, std::cout);
  else print_repos(root, std::cout);
  return kOk;
}

int cmd_apps(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << apps_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (!pa.pos.empty()) return usage_error(g, ctr("c.err.apps_args"));
  Json root;
  ApiError err;
  if (!api.get("/api/v1/apps", &root, &err)) return report_error(g, err);
  if (g.json) emit_json(root, std::cout);
  else print_apps(root, std::cout);
  return kOk;
}

int cmd_app(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << app_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (pa.pos.empty() && can_prompt(g)) {
    std::string id;
    int rc = kConfirm;
    if (!choose_app(api, g, &id, &rc)) return rc;
    pa.pos.push_back(id);
  }
  if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.app_id"));
  Json app;
  ApiError err;
  if (!api.get("/api/v1/apps/" + encode_path_segment(pa.pos[0]), &app, &err)) {
    return report_error(g, err);
  }
  if (g.json) emit_json(app, std::cout);
  else print_app(app, std::cout);
  return kOk;
}

int cmd_upload(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << upload_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (pa.pos.empty() && can_prompt(g)) {
    if (!prompt_file_paths(&pa.pos)) return kConfirm;
  }
  if (pa.pos.empty()) return usage_error(g, ctr("c.err.upload_no_files"));
  std::vector<UploadFile> files;
  std::string errmsg;
  if (!prepare_upload_files(pa.pos, fetch_upload_limits(api), &files, &errmsg)) {
    return usage_error(g, errmsg);
  }
  std::string upload_id;
  Json job;
  Json detail;
  ApiError err;
  if (!do_upload_and_wait(api, g, files, &upload_id, &job, &detail, &err)) {
    return report_error(g, err);
  }
  if (g.json) {
    Json out = Json::make_object();
    out["upload_id"] = Json::make_string(upload_id);
    out["job"] = job;
    out["upload"] = detail;
    emit_json(out, std::cout);
  } else {
    print_upload_detail(detail, std::cout);
  }
  return kOk;
}

int cmd_uploads(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << uploads_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (!pa.pos.empty()) return usage_error(g, ctr("c.err.uploads_args"));
  Json root;
  ApiError err;
  if (!api.get("/api/v1/uploads", &root, &err)) return report_error(g, err);
  if (g.json) emit_json(root, std::cout);
  else print_uploads(root, std::cout);
  return kOk;
}

int cmd_upload_show(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << upload_show_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (pa.pos.empty() && can_prompt(g)) {
    std::string id;
    int rc = kConfirm;
    if (!choose_upload(api, g, &id, &rc)) return rc;
    pa.pos.push_back(id);
  }
  if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.upload_show_id"));
  Json detail;
  ApiError err;
  if (!api.get("/api/v1/uploads/" + encode_path_segment(pa.pos[0]), &detail, &err)) {
    return report_error(g, err);
  }
  if (g.json) emit_json(detail, std::cout);
  else print_upload_detail(detail, std::cout);
  return kOk;
}

int cmd_preview(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << preview_help();
    return kOk;
  }
  if (!args.empty() && args[0] == "show") {
    std::vector<std::string> rest(args.begin() + 1, args.end());
    Parsed pa = parse_args(rest, {});
    if (!pa.error.empty()) return usage_error(g, pa.error);
    if (pa.pos.empty() && can_prompt(g)) {
      std::string id;
      int rc = kConfirm;
      if (!choose_preview(api, g, &id, &rc)) return rc;
      pa.pos.push_back(id);
    }
    if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.preview_show_id"));
    Json preview;
    ApiError err;
    if (!api.get("/api/v1/previews/" + encode_path_segment(pa.pos[0]), &preview, &err)) {
      return report_error(g, err);
    }
    if (g.json) emit_json(preview, std::cout);
    else print_preview(preview, g.show_unchanged, std::cout);
    return kOk;
  }

  Parsed pa = parse_args(args, {{"--app", true},
                                {"--appids", true},
                                {"--version-code", true}});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  std::string appid = pa.get("--app");
  std::vector<std::string> appids = parse_appids(pa.get("--appids"));
  if (!appid.empty() && appids.empty()) appids.push_back(appid);

  bool use_app = !appid.empty() || !appids.empty();
  if (pa.pos.empty() && !use_app && can_prompt(g)) {
    std::vector<std::string> modes = {ctr("c.prompt.publish_mode_upload"),
                                      ctr("c.prompt.publish_mode_app"), ctr("c.prompt.cancel")};
    int sel = -1;
    if (!prompt_choice(g, ctr("c.prompt.publish_mode_title"), modes, &sel)) return kConfirm;
    if (sel == 0) {
      std::string id;
      int rc = kConfirm;
      if (!choose_upload(api, g, &id, &rc)) return rc;
      pa.pos.push_back(id);
    } else if (sel == 1) {
      std::string id;
      int rc = kConfirm;
      if (!choose_app(api, g, &id, &rc)) return rc;
      pa.opts["--app"].push_back(id);
      appid = id;
      appids = {id};
      use_app = true;
    } else {
      return kConfirm;
    }
  }

  long long version_code = 0;
  if (pa.has("--version-code")) {
    if (!parse_version_code(pa.get("--version-code"), false, &version_code)) {
      return usage_error(g, ctrf("c.err.value", "--version-code"));
    }
  }
  Json preview;
  ApiError err;
  if (use_app) {
    if (pa.pos.size() > 1) return usage_error(g, ctr("c.err.preview_id"));
    if (pa.pos.size() == 1) {
      // upload id + appids -> preview from upload
      int prc = prompt_upload_appids(api, g, pa.pos[0], &appids);
      if (prc != kOk) return prc;
      if (!create_preview_from_upload(api, pa.pos[0], appids, &preview, &err)) {
        return report_error(g, err);
      }
    } else if (appids.size() == 1) {
      if (!create_preview_for_app(api, appids[0], version_code, &preview, &err)) {
        return report_error(g, err);
      }
    } else {
      if (version_code > 0) return usage_error(g, ctr("c.err.version_code_single"));
      Json body = Json::make_object();
      Json arr = Json::make_array();
      for (const auto& id : appids) arr.push_back(Json::make_string(id));
      body["appids"] = std::move(arr);
      if (!api.post("/api/v1/previews", body, &preview, &err)) return report_error(g, err);
    }
  } else {
    if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.preview_id"));
    int prc = prompt_upload_appids(api, g, pa.pos[0], &appids);
    if (prc != kOk) return prc;
    if (!create_preview_from_upload(api, pa.pos[0], appids, &preview, &err)) {
      return report_error(g, err);
    }
  }
  if (g.json) emit_json(preview, std::cout);
  else print_preview(preview, g.show_unchanged, std::cout);
  return kOk;
}

int cmd_publish(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << publish_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {{"--upload", true},
                                {"--preview", true},
                                {"--app", true},
                                {"--appids", true},
                                {"--version-code", true},
                                {"--yes", false},
                                {"--ack", false},
                                {"--dry-run", false},
                                {"--typed", true}});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  bool has_upload = pa.has("--upload");
  bool has_preview = pa.has("--preview");
  bool has_app = pa.has("--app") || pa.has("--appids");

  if (!has_upload && !has_preview && !has_app && pa.pos.empty() && can_prompt(g)) {
    std::vector<std::string> modes = {ctr("c.prompt.publish_mode_upload"),
                                      ctr("c.prompt.publish_mode_preview"),
                                      ctr("c.prompt.publish_mode_app"),
                                      ctr("c.prompt.publish_mode_files"),
                                      ctr("c.prompt.cancel")};
    int sel = -1;
    if (!prompt_choice(g, ctr("c.prompt.publish_mode_title"), modes, &sel)) return kConfirm;
    if (sel == 0) {
      std::string id;
      int rc = kConfirm;
      if (!choose_upload(api, g, &id, &rc)) return rc;
      pa.opts["--upload"].push_back(id);
      has_upload = true;
    } else if (sel == 1) {
      std::string id;
      int rc = kConfirm;
      if (!choose_preview(api, g, &id, &rc)) return rc;
      pa.opts["--preview"].push_back(id);
      has_preview = true;
    } else if (sel == 2) {
      std::string id;
      int rc = kConfirm;
      if (!choose_app(api, g, &id, &rc)) return rc;
      pa.opts["--app"].push_back(id);
      has_app = true;
    } else if (sel == 3) {
      if (!prompt_file_paths(&pa.pos)) return kConfirm;
    } else {
      return kConfirm;
    }
  }

  int source_count = (has_upload ? 1 : 0) + (has_preview ? 1 : 0) + (has_app ? 1 : 0);
  if (source_count > 1) return usage_error(g, ctr("c.err.publish_mutual"));
  if (has_preview && !pa.pos.empty()) return usage_error(g, ctr("c.err.publish_preview_files"));
  if ((has_upload || has_app) && !pa.pos.empty()) {
    return usage_error(g, ctr("c.err.publish_upload_files"));
  }
  if (!has_upload && !has_preview && !has_app && pa.pos.empty()) {
    return usage_error(g, ctr("c.err.publish_input"));
  }
  if (has_preview && (pa.has("--app") || pa.has("--appids") || pa.has("--version-code"))) {
    return usage_error(g, ctr("c.err.publish_target_scope"));
  }
  if (has_upload && pa.has("--version-code")) {
    return usage_error(g, ctr("c.err.publish_target_scope"));
  }

  PublishOptions opts;
  opts.yes = pa.has("--yes");
  opts.ack = pa.has("--ack");
  opts.dry_run = pa.has("--dry-run");
  opts.has_typed = pa.has("--typed");
  opts.typed = pa.get("--typed");

  Json preview;
  ApiError err;
  if (has_preview) {
    const std::string preview_id = pa.get("--preview");
    if (preview_id.empty()) return usage_error(g, ctr("c.err.preview_id_empty"));
    if (!api.get("/api/v1/previews/" + encode_path_segment(preview_id), &preview, &err)) {
      return report_error(g, err);
    }
    return run_publish_flow(api, g, preview, opts);
  }

  if (has_app) {
    std::string appid = pa.get("--app");
    std::vector<std::string> appids = parse_appids(pa.get("--appids"));
    if (!appid.empty() && appids.empty()) appids.push_back(appid);
    if (appids.empty()) return usage_error(g, ctr("c.err.app_id"));
    long long version_code = 0;
    const bool has_version_code = pa.has("--version-code");
    if (has_version_code) {
      if (!parse_version_code(pa.get("--version-code"), false, &version_code)) {
        return usage_error(g, ctrf("c.err.value", "--version-code"));
      }
    }
    if (appids.size() == 1) {
      if (!create_preview_for_app(api, appids[0], version_code, &preview, &err)) {
        return report_error(g, err);
      }
    } else {
      if (has_version_code) return usage_error(g, ctr("c.err.version_code_single"));
      // Create a preview from the scanned artifacts using POST /api/v1/previews.
      Json body = Json::make_object();
      Json arr = Json::make_array();
      for (const auto& id : appids) arr.push_back(Json::make_string(id));
      body["appids"] = std::move(arr);
      if (!api.post("/api/v1/previews", body, &preview, &err)) return report_error(g, err);
    }
    return run_publish_flow(api, g, preview, opts);
  }

  std::string upload_id;
  if (has_upload) {
    upload_id = pa.get("--upload");
    if (upload_id.empty()) return usage_error(g, ctr("c.err.upload_id_empty"));
    std::vector<std::string> appids = parse_appids(pa.get("--appids"));
    int prc = prompt_upload_appids(api, g, upload_id, &appids);
    if (prc != kOk) return prc;
    if (!create_preview_from_upload(api, upload_id, appids, &preview, &err)) {
      return report_error(g, err);
    }
    return run_publish_flow(api, g, preview, opts);
  }

  std::vector<UploadFile> files;
  std::string errmsg;
  if (!prepare_upload_files(pa.pos, fetch_upload_limits(api), &files, &errmsg)) {
    return usage_error(g, errmsg);
  }
  Json job, detail;
  if (!do_upload_and_wait(api, g, files, &upload_id, &job, &detail, &err)) {
    return report_error(g, err);
  }
  if (!create_preview_from_upload(api, upload_id, {}, &preview, &err)) {
    return report_error(g, err);
  }
  return run_publish_flow(api, g, preview, opts);
}

int cmd_job(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << job_help();
    return kOk;
  }
  Parsed pa = parse_args(args, {{"--follow", false}});
  if (!pa.error.empty()) return usage_error(g, pa.error);
  if (pa.pos.empty() && can_prompt(g)) {
    std::string id;
    int rc = kConfirm;
    if (!choose_job(api, g, &id, &rc)) return rc;
    pa.pos.push_back(id);
  }
  if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.job_id"));
  const std::string job_id = pa.pos[0];
  Json job;
  ApiError err;
  if (pa.has("--follow")) {
    JobWaitOptions wo = wait_options(g);
    if (!wait_job(api, job_id, wo, &job, &err)) return report_error(g, err);
    if (g.json) emit_json(job, std::cout);
    else print_job(job, false, std::cout);
    return kOk;
  }
  if (!api.get("/api/v1/jobs/" + encode_path_segment(job_id), &job, &err)) {
    return report_error(g, err);
  }
  if (g.json) emit_json(job, std::cout);
  else print_job(job, true, std::cout);
  return kOk;
}

int cmd_metadata(const Api& api, const Global& g, const std::vector<std::string>& args) {
  if (wants_help(args)) {
    std::cout << metadata_help();
    return kOk;
  }
  if (args.empty()) return usage_error(g, ctr("c.err.metadata_need_sub"));
  const std::string sub = args[0];
  std::vector<std::string> rest(args.begin() + 1, args.end());
  if (wants_help(rest)) {
    std::cout << metadata_help();
    return kOk;
  }
  if (sub == "show") {
    Parsed pa = parse_args(rest, {});
    if (!pa.error.empty()) return usage_error(g, pa.error);
    if (pa.pos.empty() && can_prompt(g)) {
      std::string id;
      int rc = kConfirm;
      if (!choose_app(api, g, &id, &rc)) return rc;
      pa.pos.push_back(id);
    }
    if (pa.pos.size() != 1) return usage_error(g, ctr("c.err.metadata_show_id"));
    Json meta;
    ApiError err;
    if (!api.get("/api/v1/apps/" + encode_path_segment(pa.pos[0]) + "/metadata", &meta, &err)) {
      return report_error(g, err);
    }
    if (g.json) emit_json(meta, std::cout);
    else print_metadata(meta, std::cout);
    return kOk;
  }
  if (sub == "edit") {
    Parsed pa = parse_args(rest, {{"--name", true},
                                  {"--summary", true},
                                  {"--description", true},
                                  {"--license", true},
                                  {"--categories", true},
                                  {"--source-code", true},
                                  {"--issue-tracker", true},
                                  {"--website", true},
                                  {"--author-name", true},
                                  {"--version-code", true},
                                  {"--version-name", true}});
    if (!pa.error.empty()) return usage_error(g, pa.error);
    if (pa.pos.size() > 1) return usage_error(g, ctr("c.err.metadata_edit_args"));
    std::string appid = pa.pos.empty() ? "" : pa.pos[0];
    if (appid.empty() && can_prompt(g)) {
      std::string id;
      int rc = kConfirm;
      if (!choose_app(api, g, &id, &rc)) return rc;
      appid = id;
    }
    if (appid.empty()) return usage_error(g, ctr("c.err.metadata_edit_args"));
    Json existing;
    ApiError err;
    if (!api.get("/api/v1/apps/" + encode_path_segment(appid) + "/metadata", &existing, &err)) {
      return report_error(g, err);
    }
    Json body = Json::make_object();
    auto add_str = [&](const char* opt, const char* key) {
      if (pa.has(opt)) body[key] = Json::make_string(pa.get(opt));
    };
    add_str("--name", "name");
    add_str("--summary", "summary");
    add_str("--description", "description");
    add_str("--license", "license");
    add_str("--source-code", "source_code");
    add_str("--issue-tracker", "issue_tracker");
    add_str("--website", "website");
    add_str("--author-name", "author_name");
    add_str("--version-name", "version_name");
    if (pa.has("--categories")) {
      Json arr = Json::make_array();
      for (const auto& c : parse_appids(pa.get("--categories"))) {
        arr.push_back(Json::make_string(c));
      }
      body["categories"] = std::move(arr);
    }
    if (pa.has("--version-code")) {
      long long vc = 0;
      if (!parse_version_code(pa.get("--version-code"), true, &vc)) {
        return usage_error(g, ctrf("c.err.value", "--version-code"));
      }
      body["version_code"] = Json::make_int(vc);
    }
    if (body.fields().empty() && can_prompt(g)) {
      auto ask = [&](const char*, const char* key, const char* label, const char* meta_key) {
        std::string value;
        std::string current = jstr(existing, meta_key);
        if (prompt_text(ctrf("c.prompt.metadata_field", label), current, &value) &&
            value != current) {
          body[key] = Json::make_string(value);
        }
      };
      ask("--name", "name", "Name", "name");
      ask("--summary", "summary", "Summary", "summary");
      ask("--description", "description", "Description", "description");
      ask("--license", "license", "License", "license");
      std::string cats_current = join(jstrs(existing, "categories"), ", ");
      std::string cats;
      if (prompt_text(ctr("c.prompt.metadata_categories"), cats_current, &cats) &&
          cats != cats_current) {
        Json arr = Json::make_array();
        for (const auto& c : parse_appids(cats)) arr.push_back(Json::make_string(c));
        body["categories"] = std::move(arr);
      }
      ask("--source-code", "source_code", "SourceCode", "source_code");
      ask("--issue-tracker", "issue_tracker", "IssueTracker", "issue_tracker");
      ask("--website", "website", "WebSite", "website");
      ask("--author-name", "author_name", "AuthorName", "author_name");
    }
    if (body.fields().empty()) return usage_error(g, ctr("c.err.metadata_edit_args"));
    Json meta;
    if (!api.put("/api/v1/apps/" + encode_path_segment(appid) + "/metadata", body, &meta, &err)) {
      return report_error(g, err);
    }
    if (g.notify) {
      desktop_notify(ctr("c.notify.metadata_saved"), appid, false);
    }
    if (g.json) emit_json(meta, std::cout);
    else {
      std::cout << ctrf("c.metadata.saved", appid) << "\n";
      print_metadata(meta, std::cout);
    }
    return kOk;
  }
  if (sub == "upload") {
    Parsed pa = parse_args(rest, {});
    if (!pa.error.empty()) return usage_error(g, pa.error);
    if (pa.pos.empty() && can_prompt(g)) {
      std::string id;
      int rc = kConfirm;
      if (!choose_app(api, g, &id, &rc)) return rc;
      pa.pos.push_back(id);
    }
    if (pa.pos.size() < 2 && can_prompt(g) && !pa.pos.empty()) {
      std::string path;
      if (!prompt_text(ctr("c.prompt.metadata_file"), "", &path) || path.empty()) return kConfirm;
      pa.pos.push_back(expand_tilde_path(path));
    }
    if (pa.pos.size() != 2) return usage_error(g, ctr("c.err.metadata_upload_args"));
    std::vector<UploadFile> files;
    std::string errmsg;
    if (!prepare_upload_files({pa.pos[1]}, UploadLimits{}, &files, &errmsg)) {
      return usage_error(g, errmsg);
    }
    Json meta;
    ApiError err;
    if (!api.post_multipart("/api/v1/apps/" + encode_path_segment(pa.pos[0]) + "/metadata", {},
                            files, &meta, &err)) {
      return report_error(g, err);
    }
    if (g.notify) desktop_notify(ctr("c.notify.metadata_saved"), pa.pos[0], false);
    if (g.json) emit_json(meta, std::cout);
    else {
      std::cout << ctrf("c.metadata.saved", pa.pos[0]) << "\n";
      print_metadata(meta, std::cout);
    }
    return kOk;
  }
  return usage_error(g, ctr("c.err.metadata_need_sub"));
}

int run_interactive_menu(const Api& api, const Global& g) {
  while (true) {
    std::vector<std::string> actions = {
        ctr("c.menu.upload"),    ctr("c.menu.preview"),  ctr("c.menu.publish"),
        ctr("c.menu.uploads"),   ctr("c.menu.upload_show"), ctr("c.menu.jobs"),
        ctr("c.menu.apps"),      ctr("c.menu.app"),      ctr("c.menu.metadata"),
        ctr("c.menu.repos"),     ctr("c.menu.info"),     ctr("c.menu.quit")};
    int sel = -1;
    if (!prompt_choice(g, ctr("c.menu.title"), actions, &sel)) return kOk;
    int rc = kOk;
    switch (sel) {
      case 0: rc = cmd_upload(api, g, {}); break;
      case 1: rc = cmd_preview(api, g, {}); break;
      case 2: rc = cmd_publish(api, g, {}); break;
      case 3: rc = cmd_uploads(api, g, {}); break;
      case 4: rc = cmd_upload_show(api, g, {}); break;
      case 5: rc = cmd_job(api, g, {}); break;
      case 6: rc = cmd_apps(api, g, {}); break;
      case 7: rc = cmd_app(api, g, {}); break;
      case 8: {
        std::vector<std::string> meta_actions = {
            ctr("c.prompt.metadata_show"), ctr("c.prompt.metadata_edit"),
            ctr("c.prompt.metadata_upload"), ctr("c.prompt.cancel")};
        int ms = -1;
        if (!prompt_choice(g, ctr("c.prompt.choose_metadata_action"), meta_actions, &ms)) break;
        if (ms == 0) rc = cmd_metadata(api, g, {"show"});
        else if (ms == 1) rc = cmd_metadata(api, g, {"edit"});
        else if (ms == 2) rc = cmd_metadata(api, g, {"upload"});
        break;
      }
      case 9: rc = cmd_repos(api, g, {}); break;
      case 10: rc = cmd_info(api, g, {}); break;
      default: return kOk;
    }
    if (rc == kUsage) return rc;
    if (rc == kConfirm) std::cerr << ctr("c.err.operation_canceled") << "\n";
  }
}

void print_usage_for(const std::string& command) {
  if (command == "info") std::cout << info_help();
  else if (command == "repos") std::cout << repos_help();
  else if (command == "apps") std::cout << apps_help();
  else if (command == "app") std::cout << app_help();
  else if (command == "upload") std::cout << upload_help();
  else if (command == "uploads") std::cout << uploads_help();
  else if (command == "upload-show") std::cout << upload_show_help();
  else if (command == "preview") std::cout << preview_help();
  else if (command == "publish") std::cout << publish_help();
  else if (command == "job") std::cout << job_help();
  else if (command == "metadata") std::cout << metadata_help();
  else std::cout << main_usage();
}

bool valid_lang_setting(const std::string& raw) {
  std::string s = lower_ascii(raw);
  return s == "auto" || s == "zh" || s == "zh-cn" || s == "zh_cn" || s == "en" ||
         s == "en-us" || s == "en_us";
}

}  // namespace
}  // namespace frt::client

int main(int argc, char** argv) {
  using namespace frt::client;

  std::vector<std::string> raw;
  for (int i = 1; i < argc; ++i) raw.emplace_back(argv[i]);
  std::vector<std::string> remaining;
  Global g = prescan(raw, &remaining);
  if (g.non_interactive) g.json = true;

  if (!g.lang.empty()) {
    if (!valid_lang_setting(g.lang)) {
      // set language first so the error is localized in the default locale
      frt::set_language_setting("auto");
      std::string msg = ctrf("c.err.bad_lang", g.lang);
      if (g.json) {
        ApiError e;
        e.code = "usage_error";
        e.message = msg;
        emit_error_json(e, std::cerr);
      } else {
        std::cerr << msg << "\n";
      }
      return kUsage;
    }
    frt::set_language_setting(lower_ascii(g.lang));
  } else {
    frt::set_language_setting("auto");
  }

  if (!g.error.empty()) return usage_error(g, g.error);

  if (g.version) {
    if (g.json) {
      Json v = Json::make_object();
      v["name"] = Json::make_string("fdroid-repo-client");
      v["version"] = Json::make_string(FRT_VERSION);
      emit_json(v, std::cout);
    } else {
      std::cout << "fdroid-repo-client " FRT_VERSION << "\n";
    }
    return kOk;
  }
  if (!remaining.empty() && (remaining[0] == "-h" || remaining[0] == "--help")) {
    std::cout << main_usage();
    return kOk;
  }
  if (!remaining.empty() && remaining[0] == "help") {
    if (remaining.size() == 1) std::cout << main_usage();
    else print_usage_for(remaining[1]);
    return kOk;
  }
  if (remaining.empty() && !can_prompt(g)) {
    if (g.json) {
      ApiError e;
      e.code = "usage_error";
      e.message = ctr("c.err.no_command");
      emit_error_json(e, std::cerr);
    } else {
      std::cerr << main_usage();
    }
    return kUsage;
  }

  ClientConfig cfg;
  if (!load_client_config(g.config_path, &cfg)) {
    if (g.json) {
      ApiError e;
      e.code = "config_error";
      e.message = cfg.error;
      emit_error_json(e, std::cerr);
    } else {
      std::cerr << ctrf("c.err.api", cfg.error) << "\n";
    }
    return kConfig;
  }
  if (g.lang.empty() && !cfg.language.empty() && lower_ascii(cfg.language) != "auto") {
    if (!valid_lang_setting(cfg.language)) {
      std::string msg = ctrf("c.cfg.bad_lang", cfg.language);
      if (g.json) {
        ApiError e;
        e.code = "config_error";
        e.message = msg;
        emit_error_json(e, std::cerr);
      } else {
        std::cerr << ctrf("c.err.api", msg) << "\n";
      }
      return kConfig;
    }
    frt::set_language_setting(cfg.language);
  }
  if (g.server.empty()) {
    if (const char* env = std::getenv("FDROID_REPO_SERVER"); env && *env) g.server = env;
    else if (const char* env2 = std::getenv("FRT_SERVER"); env2 && *env2) g.server = env2;
    else g.server = cfg.server;
  }
  if (!g.show_unchanged_set) g.show_unchanged = cfg.show_unchanged;
  g.notify = g.no_notify ? false : cfg.notify;

  Endpoint ep;
  std::string ep_err;
  if (!parse_endpoint(g.server, &ep, &ep_err)) {
    std::string msg = ctrf("c.err.server_address", g.server, ep_err);
    if (g.json) {
      ApiError e;
      e.code = "config_error";
      e.message = msg;
      emit_error_json(e, std::cerr);
    } else {
      std::cerr << ctrf("c.err.api", msg) << "\n";
    }
    return kConfig;
  }
  Api api(ep);

  if (remaining.empty()) return run_interactive_menu(api, g);
  std::vector<std::string> args(remaining.begin() + 1, remaining.end());
  const std::string command = remaining[0];
  if (command == "menu") return run_interactive_menu(api, g);
  if (command == "info") return cmd_info(api, g, args);
  if (command == "repos") return cmd_repos(api, g, args);
  if (command == "apps") return cmd_apps(api, g, args);
  if (command == "app") return cmd_app(api, g, args);
  if (command == "upload") return cmd_upload(api, g, args);
  if (command == "uploads") return cmd_uploads(api, g, args);
  if (command == "upload-show") return cmd_upload_show(api, g, args);
  if (command == "preview") return cmd_preview(api, g, args);
  if (command == "publish") return cmd_publish(api, g, args);
  if (command == "job") return cmd_job(api, g, args);
  if (command == "metadata") return cmd_metadata(api, g, args);
  std::string msg = ctrf("c.err.unknown_command", command);
  if (g.json) {
    ApiError e;
    e.code = "usage_error";
    e.message = msg;
    emit_error_json(e, std::cerr);
  } else {
    std::cerr << ctrf("c.err.api", msg) << "\n";
    std::cerr << ctr("c.err.run_help") << "\n";
  }
  return kUsage;
}
