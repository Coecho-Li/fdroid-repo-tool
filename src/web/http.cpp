#include "http.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

namespace frt::web {
namespace {

constexpr std::size_t kMaxHeader = 32 * 1024;
constexpr std::size_t kMaxMultipartHeaders = 64 * 1024;
constexpr std::size_t kMaxFieldBytes = 1024 * 1024;

volatile sig_atomic_t g_signal_stop = 0;

void on_signal(int) { g_signal_stop = 1; }

void sd_notify(const char* text) {
  const char* sock = std::getenv("NOTIFY_SOCKET");
  if (sock == nullptr || *sock == '\0' || text == nullptr) return;
  std::string path(sock);
  if (path[0] == '@') {
    // Abstract namespace socket: keep the leading NUL byte.
    path[0] = '\0';
  }
  if (path.size() >= sizeof(sockaddr_un::sun_path)) return;
  sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, path.data(), path.size());
  socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size());
  if (path[0] != '\0') ++len;  // include the terminating NUL for filesystem sockets
  int fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return;
  (void)::sendto(fd, text, std::strlen(text),
#ifdef MSG_NOSIGNAL
                 MSG_NOSIGNAL,
#else
                 0,
#endif
                 reinterpret_cast<sockaddr*>(&addr), len);
  ::close(fd);
}

std::string format_tcp_url(const std::string& raw_host, const std::string& port) {
  std::string host = raw_host;
  if (host == "0.0.0.0") {
    host = "127.0.0.1";
  } else if (host == "::") {
    host = "[::]";
  } else if (host.find(':') != std::string::npos && host.front() != '[') {
    host = "[" + host + "]";
  }
  return "http://" + host + ":" + port + "/";
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string trim(std::string_view v) {
  std::size_t b = 0;
  std::size_t e = v.size();
  while (b < e && (v[b] == ' ' || v[b] == '\t' || v[b] == '\r' || v[b] == '\n')) ++b;
  while (e > b && (v[e - 1] == ' ' || v[e - 1] == '\t' || v[e - 1] == '\r' ||
                   v[e - 1] == '\n'))
    --e;
  return std::string(v.substr(b, e - b));
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

const char* reason_phrase(int status) {
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 303: return "See Other";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 410: return "Gone";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Entity";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    default: return "OK";
  }
}

bool send_all(int fd, std::string_view data) {
  std::size_t sent = 0;
  while (sent < data.size()) {
    ssize_t n = ::send(fd, data.data() + sent, data.size() - sent,
#ifdef MSG_NOSIGNAL
                       MSG_NOSIGNAL
#else
                       0
#endif
    );
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (n == 0) return false;
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

void send_response(int fd, const Response& r) {
  std::ostringstream head;
  head << "HTTP/1.1 " << r.status << ' ' << reason_phrase(r.status) << "\r\n"
       << "Content-Type: " << r.content_type << "\r\n"
       << "Content-Length: " << r.body.size() << "\r\n"
       << "Connection: close\r\n"
       << "Cache-Control: no-store\r\n"
       << "X-Content-Type-Options: nosniff\r\n";
  for (const auto& [k, v] : r.headers) head << k << ": " << v << "\r\n";
  head << "\r\n";
  std::string head_str = head.str();
  if (!send_all(fd, head_str)) return;
  if (!send_all(fd, r.body)) return;
  ::shutdown(fd, SHUT_WR);
}

struct ListenSpec {
  bool unix_socket = false;
  std::string unix_path;
  std::string host = "127.0.0.1";
  std::string port = "8080";
};

ListenSpec parse_listen(const std::string& spec) {
  ListenSpec s;
  if (spec.empty()) return s;
  if (spec.rfind("unix:", 0) == 0) {
    s.unix_socket = true;
    std::string path = spec.substr(5);
    if (path.rfind("//", 0) == 0) path = path.substr(2);
    s.unix_path = path;
    return s;
  }
  std::string value = spec;
  if (!value.empty() && value[0] == '[') {
    auto close = value.find(']');
    if (close != std::string::npos) {
      s.host = value.substr(1, close - 1);
      if (close + 1 < value.size() && value[close + 1] == ':') s.port = value.substr(close + 2);
    }
    return s;
  }
  auto colon = value.rfind(':');
  if (colon == std::string::npos) {
    s.port = value;
  } else {
    std::string host = value.substr(0, colon);
    if (!host.empty()) s.host = host;
    s.port = value.substr(colon + 1);
  }
  return s;
}

std::string extract_ct_param(const std::string& value, const std::string& key) {
  std::string low = lower(value);
  std::size_t pos = 0;
  while (pos < low.size()) {
    std::size_t semi = low.find(';', pos);
    std::string part = trim(value.substr(pos, semi == std::string::npos ? std::string::npos
                                                                       : semi - pos));
    std::string lpart = lower(part);
    if (lpart.rfind(key + "=", 0) == 0) {
      std::string v = trim(part.substr(key.size() + 1));
      if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
        v = v.substr(1, v.size() - 2);
      }
      return v;
    }
    if (semi == std::string::npos) break;
    pos = semi + 1;
  }
  return {};
}

bool parse_headers_block(const std::string& block, std::string* disp, std::string* ctype) {
  std::size_t pos = 0;
  while (pos <= block.size()) {
    std::size_t nl = block.find("\r\n", pos);
    std::string line =
        block.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    if (!line.empty()) {
      auto colon = line.find(':');
      if (colon != std::string::npos) {
        std::string name = lower(trim(line.substr(0, colon)));
        std::string value = trim(line.substr(colon + 1));
        if (name == "content-disposition") *disp = value;
        else if (name == "content-type") *ctype = value;
      }
    }
    if (nl == std::string::npos) break;
    pos = nl + 2;
  }
  return true;
}

std::string disposition_param(const std::string& header, const std::string& key) {
  std::string low = lower(header);
  std::string needle = key + "=";
  std::size_t pos = 0;
  while ((pos = low.find(needle, pos)) != std::string::npos) {
    bool boundary_ok = pos == 0 || low[pos - 1] == ';' || low[pos - 1] == ' ' ||
                       low[pos - 1] == '\t';
    if (boundary_ok) {
      std::size_t vpos = pos + needle.size();
      while (vpos < header.size() && (header[vpos] == ' ' || header[vpos] == '\t')) ++vpos;
      if (vpos < header.size() && header[vpos] == '"') {
        std::string out;
        ++vpos;
        while (vpos < header.size() && header[vpos] != '"') {
          if (header[vpos] == '\\' && vpos + 1 < header.size()) ++vpos;
          out.push_back(header[vpos++]);
        }
        return out;
      }
      std::size_t end = header.find(';', vpos);
      return trim(header.substr(vpos, end == std::string::npos ? std::string::npos : end - vpos));
    }
    pos += needle.size();
  }
  return {};
}

std::string safe_basename(std::string name) {
  std::replace(name.begin(), name.end(), '\\', '/');
  auto slash = name.rfind('/');
  if (slash != std::string::npos) name = name.substr(slash + 1);
  std::string out;
  out.reserve(name.size());
  for (unsigned char c : name) {
    if (c < 0x20 || c == 0x7f) continue;
    out.push_back(static_cast<char>(c));
  }
  if (out.size() > 255) out = out.substr(0, 255);
  return out;
}

class MultipartParser {
 public:
  MultipartParser(Request* req, std::string boundary, const ServerOptions& opts)
      : req_(req), boundary_(std::move(boundary)), opts_(opts) {
    delimiter_ = "\r\n--" + boundary_;
  }

  ~MultipartParser() { cleanup_current(); }

  bool feed(const char* data, std::size_t len, std::string* err) {
    if (state_ == State::Done) return true;
    buf_.append(data, len);
    return process(err);
  }

  bool finish(std::string* err) {
    if (state_ == State::Done) return true;
    if (err) *err = "truncated multipart body";
    return false;
  }

  bool done() const { return state_ == State::Done; }

  void rollback() {
    cleanup_current();
    for (const auto& f : req_->files) {
      std::error_code ec;
      fs::remove(f.path, ec);
    }
    req_->files.clear();
    req_->form.clear();
    req_->form_all.clear();
  }

 private:
  enum class State { Preamble, AfterBoundary, Headers, Body, Done };

  bool process(std::string* err) {
    for (;;) {
      if (state_ == State::Preamble) {
        std::string token = "--" + boundary_;
        auto pos = buf_.find(token);
        if (pos == std::string::npos) {
          if (buf_.size() > token.size() + 4096) {
            if (err) *err = "multipart boundary not found";
            return false;
          }
          return true;
        }
        buf_.erase(0, pos + token.size());
        state_ = State::AfterBoundary;
      } else if (state_ == State::AfterBoundary) {
        if (buf_.size() < 2) return true;
        if (buf_.compare(0, 2, "--") == 0) {
          state_ = State::Done;
          buf_.clear();
          return true;
        }
        if (buf_.compare(0, 2, "\r\n") != 0) {
          if (err) *err = "malformed multipart boundary";
          return false;
        }
        buf_.erase(0, 2);
        state_ = State::Headers;
      } else if (state_ == State::Headers) {
        auto pos = buf_.find("\r\n\r\n");
        if (pos == std::string::npos) {
          if (buf_.size() > kMaxMultipartHeaders) {
            if (err) *err = "multipart part headers too large";
            return false;
          }
          return true;
        }
        std::string block = buf_.substr(0, pos);
        buf_.erase(0, pos + 4);
        if (!begin_part(block, err)) return false;
        state_ = State::Body;
      } else if (state_ == State::Body) {
        auto pos = buf_.find(delimiter_);
        if (pos != std::string::npos) {
          if (!write_current(buf_.data(), pos, err)) return false;
          buf_.erase(0, pos + delimiter_.size());
          if (!finish_part(err)) return false;
          state_ = State::AfterBoundary;
        } else {
          std::size_t keep = delimiter_.size() - 1;
          if (buf_.size() > keep) {
            std::size_t n = buf_.size() - keep;
            if (!write_current(buf_.data(), n, err)) return false;
            buf_.erase(0, n);
          }
          return true;
        }
      } else {
        return true;
      }
    }
  }

  bool begin_part(const std::string& block, std::string* err) {
    std::string disp;
    std::string ctype;
    parse_headers_block(block, &disp, &ctype);
    if (lower(disp).rfind("form-data", 0) != 0) {
      if (err) *err = "multipart part is not form-data";
      return false;
    }
    current_field_ = disposition_param(disp, "name");
    std::string low = lower(disp);
    bool is_file = low.find("filename=") != std::string::npos ||
                   low.find("filename*=") != std::string::npos;
    current_filename_ = is_file ? safe_basename(disposition_param(disp, "filename")) : "";
    current_type_ = ctype;
    current_size_ = 0;
    current_is_file_ = is_file;
    if (is_file) {
      if (req_->files.size() >= opts_.max_upload_files) {
        if (err) *err = "too many files in upload";
        return false;
      }
      if (!open_temp_file(err)) return false;
    } else {
      field_value_.clear();
    }
    if (current_field_.empty()) {
      if (err) *err = "multipart part has no name";
      return false;
    }
    return true;
  }

  bool open_temp_file(std::string* err) {
    fs::path dir = opts_.upload_tmp_dir;
    if (dir.empty()) {
      std::error_code ec;
      dir = fs::temp_directory_path(ec) / "frt-uploads";
    }
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
      if (err) *err = "cannot create upload temp directory: " + ec.message();
      return false;
    }
    std::string templ = (dir / "upload-XXXXXX").string();
    std::vector<char> buf(templ.begin(), templ.end());
    buf.push_back('\0');
    int fd = ::mkstemp(buf.data());
    if (fd < 0) {
      if (err) *err = std::string("cannot create temp file: ") + std::strerror(errno);
      return false;
    }
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    current_fd_ = fd;
    current_path_ = buf.data();
    return true;
  }

  bool write_current(const char* data, std::size_t len, std::string* err) {
    if (len == 0) return true;
    if (current_is_file_) {
      std::size_t off = 0;
      while (off < len) {
        ssize_t n = ::write(current_fd_, data + off, len - off);
        if (n < 0) {
          if (errno == EINTR) continue;
          if (err) *err = std::string("cannot write upload: ") + std::strerror(errno);
          return false;
        }
        off += static_cast<std::size_t>(n);
      }
      current_size_ += len;
    } else {
      if (field_value_.size() + len > kMaxFieldBytes) {
        if (err) *err = "multipart field too large";
        return false;
      }
      field_value_.append(data, len);
      current_size_ += len;
    }
    return true;
  }

  bool finish_part(std::string* err) {
    (void)err;
    if (current_is_file_) {
      if (current_fd_ >= 0) {
        ::close(current_fd_);
        current_fd_ = -1;
      }
      UploadedFile f;
      f.field = current_field_;
      f.filename = current_filename_;
      f.path = current_path_;
      f.content_type = current_type_;
      f.size = current_size_;
      req_->files.push_back(std::move(f));
      current_path_.clear();
    } else {
      req_->form[current_field_] = field_value_;
      req_->form_all[current_field_].push_back(std::move(field_value_));
      field_value_.clear();
    }
    current_is_file_ = false;
    return true;
  }

  void cleanup_current() {
    if (current_fd_ >= 0) {
      ::close(current_fd_);
      current_fd_ = -1;
    }
    if (!current_path_.empty()) {
      std::error_code ec;
      fs::remove(current_path_, ec);
      current_path_.clear();
    }
  }

  Request* req_;
  std::string boundary_;
  ServerOptions opts_;
  std::string delimiter_;
  State state_ = State::Preamble;
  std::string buf_;
  std::string current_field_;
  std::string current_filename_;
  std::string current_type_;
  fs::path current_path_;
  int current_fd_ = -1;
  bool current_is_file_ = false;
  std::uint64_t current_size_ = 0;
  std::string field_value_;
};

void cleanup_request_files(Request* req) {
  for (const auto& f : req->files) {
    std::error_code ec;
    fs::remove(f.path, ec);
  }
}

}  // namespace

std::string url_decode(std::string_view s, bool plus_as_space) {
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (plus_as_space && c == '+') {
      out.push_back(' ');
      continue;
    }
    if (c == '%' && i + 2 < s.size()) {
      int hi = hex_value(s[i + 1]);
      int lo = hex_value(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>(hi * 16 + lo));
        i += 2;
        continue;
      }
    }
    out.push_back(c);
  }
  return out;
}

std::string url_encode(std::string_view s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0x0f]);
    }
  }
  return out;
}

std::string html_escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 16);
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&#39;"; break;
      default: out.push_back(c);
    }
  }
  return out;
}

std::vector<std::pair<std::string, std::string>> parse_pairs(std::string_view s,
                                                             bool plus_as_space) {
  std::vector<std::pair<std::string, std::string>> out;
  std::size_t start = 0;
  while (start <= s.size()) {
    auto amp = s.find('&', start);
    std::string_view pair = s.substr(start, amp == std::string_view::npos ? std::string_view::npos
                                                                         : amp - start);
    if (!pair.empty()) {
      auto eq = pair.find('=');
      std::string key;
      std::string value;
      if (eq == std::string_view::npos) {
        key = url_decode(pair, plus_as_space);
      } else {
        key = url_decode(pair.substr(0, eq), plus_as_space);
        value = url_decode(pair.substr(eq + 1), plus_as_space);
      }
      if (!key.empty()) out.emplace_back(std::move(key), std::move(value));
    }
    if (amp == std::string_view::npos) break;
    start = amp + 1;
  }
  return out;
}

std::string Request::param(std::string_view name, std::string def) const {
  auto f = form.find(std::string(name));
  if (f != form.end()) return f->second;
  auto q = query.find(std::string(name));
  if (q != query.end()) return q->second;
  return def;
}

std::vector<std::string> Request::params(std::string_view name) const {
  auto f = form_all.find(std::string(name));
  if (f != form_all.end() && !f->second.empty()) return f->second;
  auto q = query_all.find(std::string(name));
  if (q != query_all.end()) return q->second;
  return {};
}

Response Response::html(std::string body, int status) {
  Response r;
  r.status = status;
  r.body = std::move(body);
  return r;
}

Response Response::text(std::string body, int status) {
  Response r;
  r.status = status;
  r.content_type = "text/plain; charset=utf-8";
  r.body = std::move(body);
  return r;
}

Response Response::json(Json body, int status) {
  Response r;
  r.status = status;
  r.content_type = "application/json; charset=utf-8";
  r.body = body.dump();
  return r;
}

Response Response::redirect(std::string location) {
  Response r;
  r.status = 303;
  r.headers.emplace_back("Location", std::move(location));
  r.body = "";
  return r;
}

Server::Server(std::string listen, Handler handler, ServerOptions options)
    : listen_(std::move(listen)),
      handler_(std::move(handler)),
      options_(std::move(options)) {}

Server::~Server() {
  stop();
  join_threads();
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (!unix_path_.empty()) {
    std::error_code ec;
    fs::remove(unix_path_, ec);
  }
}

bool Server::start(std::string* error) {
  // systemd socket activation: when launched by a .socket unit, LISTEN_PID
  // names this process and fd 3 is the already-bound listening stream socket.
  // Adopt it instead of binding our own address, and never unlink a socket
  // path owned by systemd.
  if (const char* listen_pid = std::getenv("LISTEN_PID"); listen_pid && *listen_pid) {
    char* pend = nullptr;
    errno = 0;
    long pid = std::strtol(listen_pid, &pend, 10);
    if (errno == 0 && pend && *pend == '\0' && pid == static_cast<long>(::getpid())) {
      const char* listen_fds = std::getenv("LISTEN_FDS");
      char* fend = nullptr;
      errno = 0;
      long nfds = listen_fds ? std::strtol(listen_fds, &fend, 10) : 0;
      if (listen_fds && errno == 0 && fend && *fend == '\0' && nfds >= 1) {
        if (nfds > 1) {
          if (error) *error = "systemd socket activation: only one listening socket is supported";
          return false;
        }
        const int fd = 3;  // SD_LISTEN_FDS_START
        int type = 0;
        socklen_t type_len = sizeof(type);
        int accepting = 0;
        socklen_t accepting_len = sizeof(accepting);
        if (::getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_len) != 0 ||
            type != SOCK_STREAM ||
            ::getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &accepting, &accepting_len) != 0 ||
            !accepting) {
          if (error) *error = "systemd socket activation: inherited fd 3 is not a listening stream socket";
          return false;
        }
        sockaddr_storage ss{};
        socklen_t ss_len = sizeof(ss);
        if (::getsockname(fd, reinterpret_cast<sockaddr*>(&ss), &ss_len) != 0) {
          if (error) {
            *error = std::string("systemd socket activation: getsockname failed: ") +
                     std::strerror(errno);
          }
          return false;
        }
        if (ss.ss_family == AF_UNIX) {
          const auto* un = reinterpret_cast<const sockaddr_un*>(&ss);
          std::size_t path_len = 0;
          if (un->sun_path[0] == '\0') {
            path_len = strnlen(un->sun_path + 1, sizeof(un->sun_path) - 1);
            url_ = "unix:@" + std::string(un->sun_path + 1, path_len);
          } else {
            path_len = strnlen(un->sun_path, sizeof(un->sun_path));
            url_ = "unix:" + std::string(un->sun_path, path_len);
          }
        } else {
          char hbuf[NI_MAXHOST] = {};
          char pbuf[NI_MAXSERV] = {};
          if (::getnameinfo(reinterpret_cast<sockaddr*>(&ss), ss_len, hbuf, sizeof(hbuf),
                            pbuf, sizeof(pbuf), NI_NUMERICHOST | NI_NUMERICSERV) != 0) {
            if (error) *error = "systemd socket activation: cannot describe inherited socket";
            return false;
          }
          url_ = format_tcp_url(hbuf, pbuf);
        }
        listen_fd_ = fd;
        return true;
      }
    }
  }

  ListenSpec spec = parse_listen(listen_);
  if (spec.unix_socket) {
    if (spec.unix_path.empty()) {
      if (error) *error = "unix listen address needs a socket path";
      return false;
    }
    sockaddr_un addr{};
    if (spec.unix_path.size() >= sizeof(addr.sun_path)) {
      if (error) *error = "unix socket path is too long: " + spec.unix_path;
      return false;
    }
    struct stat st{};
    if (::lstat(spec.unix_path.c_str(), &st) == 0) {
      if (!S_ISSOCK(st.st_mode)) {
        if (error) *error = "refusing to remove non-socket path: " + spec.unix_path;
        return false;
      }
      ::unlink(spec.unix_path.c_str());
    }
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
      if (error) *error = std::string("cannot create unix socket: ") + std::strerror(errno);
      return false;
    }
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, spec.unix_path.c_str(), sizeof(addr.sun_path) - 1);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(fd, 64) != 0) {
      if (error) {
        *error = "cannot listen on unix:" + spec.unix_path + ": " + std::strerror(errno);
      }
      ::close(fd);
      return false;
    }
    listen_fd_ = fd;
    unix_path_ = spec.unix_path;
    url_ = "unix:" + spec.unix_path;
    return true;
  }

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  addrinfo* res = nullptr;
  int rc = getaddrinfo(spec.host.empty() ? nullptr : spec.host.c_str(), spec.port.c_str(), &hints,
                       &res);
  if (rc != 0) {
    if (error) *error = std::string("cannot resolve listen address: ") + gai_strerror(rc);
    return false;
  }

  int fd = -1;
  std::string last_error = "no usable address";
  for (addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
    fd = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
    if (fd < 0) {
      last_error = std::strerror(errno);
      continue;
    }
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (::bind(fd, ai->ai_addr, ai->ai_addrlen) == 0 && ::listen(fd, 64) == 0) break;
    last_error = std::strerror(errno);
    ::close(fd);
    fd = -1;
  }
  freeaddrinfo(res);
  if (fd < 0) {
    if (error) *error = "cannot listen on " + listen_ + ": " + last_error;
    return false;
  }
  listen_fd_ = fd;

  sockaddr_storage ss{};
  socklen_t len = sizeof ss;
  std::string host = spec.host;
  std::string port = spec.port;
  if (::getsockname(fd, reinterpret_cast<sockaddr*>(&ss), &len) == 0) {
    char hbuf[NI_MAXHOST] = {};
    char pbuf[NI_MAXSERV] = {};
    if (getnameinfo(reinterpret_cast<sockaddr*>(&ss), len, hbuf, sizeof hbuf, pbuf, sizeof pbuf,
                    NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
      host = hbuf;
      port = pbuf;
    }
  }
  url_ = format_tcp_url(host, port);
  return true;
}

void Server::join_threads() {
  std::unique_lock<std::mutex> lock(conn_mu_);
  conn_cv_.wait(lock, [this] { return active_connections_ == 0; });
}

void Server::run() {
  running_ = true;
  g_signal_stop = 0;
  struct sigaction sa {};
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);
  sd_notify("READY=1\n");

  while (running_ && !g_signal_stop) {
    pollfd p{listen_fd_, POLLIN, 0};
    int rc = ::poll(&p, 1, 250);
    if (rc < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (rc == 0 || !(p.revents & POLLIN)) continue;
    sockaddr_storage peer{};
    socklen_t plen = sizeof peer;
    int client = ::accept4(listen_fd_, reinterpret_cast<sockaddr*>(&peer), &plen, SOCK_CLOEXEC);
    if (client < 0) {
      if (errno == EINTR) continue;
      continue;
    }
    {
      std::lock_guard<std::mutex> lock(conn_mu_);
      ++active_connections_;
    }
    try {
      std::thread([this, client] {
        try {
          handle_connection(client);
        } catch (...) {
        }
        std::lock_guard<std::mutex> lock(conn_mu_);
        if (--active_connections_ == 0) conn_cv_.notify_all();
      }).detach();
    } catch (...) {
      {
        std::lock_guard<std::mutex> lock(conn_mu_);
        --active_connections_;
      }
      conn_cv_.notify_all();
      ::close(client);
    }
  }
  sd_notify("STOPPING=1\n");
  running_ = false;
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  join_threads();
  if (!unix_path_.empty()) {
    std::error_code ec;
    fs::remove(unix_path_, ec);
    unix_path_.clear();
  }
}

void Server::stop() {
  running_ = false;
  if (listen_fd_ >= 0) ::shutdown(listen_fd_, SHUT_RDWR);
}

void Server::handle_connection(int fd) {
  timeval tv{60, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

  Request req;
  auto fail = [&](int status, const std::string& code, const std::string& message) {
    if (req.is_api()) {
      Json err = Json::make_object();
      err["code"] = Json::make_string(code);
      err["message"] = Json::make_string(message);
      Json root = Json::make_object();
      root["error"] = std::move(err);
      send_response(fd, Response::json(std::move(root), status));
    } else {
      send_response(fd, Response::text(message + "\n", status));
    }
    ::close(fd);
  };

  std::string buf;
  std::size_t header_end = std::string::npos;
  while (header_end == std::string::npos) {
    if (buf.size() > kMaxHeader) {
      fail(413, "request_too_large", "request headers too large");
      return;
    }
    char chunk[8192];
    ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) continue;
      fail(400, "bad_request", "malformed request");
      return;
    }
    buf.append(chunk, static_cast<std::size_t>(n));
    header_end = buf.find("\r\n\r\n");
  }

  std::string head = buf.substr(0, header_end);
  std::string body = buf.substr(header_end + 4);

  std::istringstream lines(head);
  std::string line;
  if (!std::getline(lines, line)) {
    fail(400, "bad_request", "malformed request");
    return;
  }
  if (!line.empty() && line.back() == '\r') line.pop_back();
  {
    std::istringstream first(line);
    std::string target;
    std::string version;
    if (!(first >> req.method >> target >> version)) {
      fail(400, "bad_request", "malformed request line");
      return;
    }
    if (version.rfind("HTTP/", 0) != 0) {
      fail(400, "bad_request", "unsupported HTTP version");
      return;
    }
    auto qpos = target.find('?');
    req.path = url_decode(target.substr(0, qpos), false);
    if (qpos != std::string::npos) {
      for (auto& [k, v] : parse_pairs(target.substr(qpos + 1), true)) {
        req.query.emplace(k, v);
        req.query_all[k].push_back(std::move(v));
      }
    }
  }

  std::map<std::string, std::string>& headers = req.headers;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    auto colon = line.find(':');
    if (colon == std::string::npos) continue;
    headers[lower(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
  }
  req.content_type = headers.count("content-type") ? headers["content-type"] : "";
  std::string ct_lower = lower(req.content_type);

  if (headers.count("transfer-encoding")) {
    fail(411, "length_required", "chunked request bodies are not supported");
    return;
  }
  std::size_t content_length = 0;
  if (auto it = headers.find("content-length"); it != headers.end()) {
    char* end = nullptr;
    errno = 0;
    unsigned long long v = std::strtoull(it->second.c_str(), &end, 10);
    if (errno != 0 || end == it->second.c_str() || !end || *end != '\0') {
      fail(400, "bad_request", "invalid Content-Length");
      return;
    }
    content_length = static_cast<std::size_t>(v);
  }

  const bool multipart = req.method == "POST" || req.method == "PUT" || req.method == "PATCH"
                             ? ct_lower.rfind("multipart/form-data", 0) == 0
                             : false;
  if (multipart) {
    if (content_length > options_.max_upload_bytes) {
      fail(413, "upload_too_large", "upload exceeds size limit");
      return;
    }
    std::string boundary = extract_ct_param(req.content_type, "boundary");
    if (boundary.empty() || boundary.find('\r') != std::string::npos ||
        boundary.find('\n') != std::string::npos) {
      fail(400, "bad_request", "multipart boundary is missing or invalid");
      return;
    }
    MultipartParser parser(&req, boundary, options_);
    std::string perr;
    if (body.size() > content_length) body.resize(content_length);
    if (content_length > 0 && !body.empty()) {
      if (!parser.feed(body.data(), body.size(), &perr)) {
        parser.rollback();
        fail(400, perr.find("too many files") != std::string::npos ? "too_many_files" : "bad_request",
             perr);
        return;
      }
    }
    std::size_t received = body.size();
    while (received < content_length) {
      char chunk[64 * 1024];
      std::size_t want = std::min<std::size_t>(sizeof chunk, content_length - received);
      ssize_t n = ::recv(fd, chunk, want, 0);
      if (n <= 0) {
        if (n < 0 && errno == EINTR) continue;
        parser.rollback();
        fail(400, "bad_request", "incomplete request body");
        return;
      }
      received += static_cast<std::size_t>(n);
      if (!parser.feed(chunk, static_cast<std::size_t>(n), &perr)) {
        parser.rollback();
        fail(400, perr.find("too many files") != std::string::npos ? "too_many_files" : "bad_request",
             perr);
        return;
      }
    }
    if (!parser.finish(&perr)) {
      parser.rollback();
      fail(400, "bad_request", perr);
      return;
    }
  } else {
    if (content_length > options_.max_body_bytes) {
      fail(413, req.is_api() ? "request_too_large" : "request_too_large",
           "request body too large");
      return;
    }
    if (body.size() > content_length) body.resize(content_length);
    while (body.size() < content_length) {
      char chunk[64 * 1024];
      std::size_t want = std::min<std::size_t>(sizeof chunk, content_length - body.size());
      ssize_t n = ::recv(fd, chunk, want, 0);
      if (n <= 0) {
        if (n < 0 && errno == EINTR) continue;
        fail(400, "bad_request", "incomplete request body");
        return;
      }
      body.append(chunk, static_cast<std::size_t>(n));
    }
    body.resize(content_length);
    req.body = std::move(body);
    if (ct_lower.find("application/x-www-form-urlencoded") != std::string::npos) {
      for (auto& [k, v] : parse_pairs(req.body, true)) {
        req.form.emplace(k, v);
        req.form_all[k].push_back(std::move(v));
      }
    }
  }

  Response response;
  try {
    response = handler_(req);
  } catch (const std::exception& e) {
    if (req.is_api()) {
      Json err = Json::make_object();
      err["code"] = Json::make_string("internal_error");
      err["message"] = Json::make_string(e.what());
      Json root = Json::make_object();
      root["error"] = std::move(err);
      response = Response::json(std::move(root), 500);
    } else {
      response = Response::text(std::string("internal error: ") + e.what() + "\n", 500);
    }
  } catch (...) {
    if (req.is_api()) {
      Json err = Json::make_object();
      err["code"] = Json::make_string("internal_error");
      err["message"] = Json::make_string("internal error");
      Json root = Json::make_object();
      root["error"] = std::move(err);
      response = Response::json(std::move(root), 500);
    } else {
      response = Response::text("internal error\n", 500);
    }
  }
  send_response(fd, response);
  cleanup_request_files(&req);
  ::close(fd);
}

}  // namespace frt::web
