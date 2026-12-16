#include "http.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <thread>

namespace frt::web {
namespace {

constexpr std::size_t kMaxHeader = 32 * 1024;
constexpr std::size_t kMaxBody = 4 * 1024 * 1024;

volatile sig_atomic_t g_signal_stop = 0;

void on_signal(int) { g_signal_stop = 1; }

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
    case 303: return "See Other";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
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
  std::string host = "127.0.0.1";
  std::string port = "8080";
};

ListenSpec parse_listen(const std::string& spec) {
  ListenSpec s;
  if (spec.empty()) return s;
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

Response Response::redirect(std::string location) {
  Response r;
  r.status = 303;
  r.headers.emplace_back("Location", std::move(location));
  r.body = "";
  return r;
}

Server::Server(std::string listen, Handler handler)
    : listen_(std::move(listen)), handler_(std::move(handler)) {}

Server::~Server() {
  stop();
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
}

bool Server::start(std::string* error) {
  ListenSpec spec = parse_listen(listen_);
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
  if (host == "0.0.0.0" || host == "::") host = host == "::" ? "[::]" : "127.0.0.1";
  url_ = "http://" + host + ":" + port + "/";
  return true;
}

void Server::run() {
  running_ = true;
  struct sigaction sa {};
  sa.sa_handler = on_signal;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);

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
    try {
      std::thread([this, client] { handle_connection(client); }).detach();
    } catch (...) {
      ::close(client);
    }
  }
  running_ = false;
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
}

void Server::stop() {
  running_ = false;
  if (listen_fd_ >= 0) ::shutdown(listen_fd_, SHUT_RDWR);
}

void Server::handle_connection(int fd) {
  timeval tv{15, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

  auto fail = [fd](int status) {
    Response r = Response::text(std::string(reason_phrase(status)) + "\n", status);
    send_response(fd, r);
    ::close(fd);
  };

  std::string buf;
  std::size_t header_end = std::string::npos;
  while (header_end == std::string::npos) {
    if (buf.size() > kMaxHeader) {
      fail(413);
      return;
    }
    char chunk[8192];
    ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
    if (n <= 0) {
      fail(400);
      return;
    }
    buf.append(chunk, static_cast<std::size_t>(n));
    header_end = buf.find("\r\n\r\n");
  }

  Request req;
  std::string head = buf.substr(0, header_end);
  std::string body = buf.substr(header_end + 4);

  std::istringstream lines(head);
  std::string line;
  if (!std::getline(lines, line)) {
    fail(400);
    return;
  }
  if (!line.empty() && line.back() == '\r') line.pop_back();
  {
    std::istringstream first(line);
    std::string target;
    std::string version;
    if (!(first >> req.method >> target >> version)) {
      fail(400);
      return;
    }
    if (version.rfind("HTTP/", 0) != 0) {
      fail(400);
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

  std::size_t content_length = 0;
  bool too_large = false;
  if (auto it = headers.find("content-length"); it != headers.end()) {
    char* end = nullptr;
    unsigned long long v = std::strtoull(it->second.c_str(), &end, 10);
    if (end == it->second.c_str()) {
      fail(400);
      return;
    }
    content_length = static_cast<std::size_t>(v);
    too_large = content_length > kMaxBody;
  }
  if (too_large) {
    fail(413);
    return;
  }
  if (headers.count("transfer-encoding")) {
    fail(411);
    return;
  }
  while (body.size() < content_length) {
    char chunk[8192];
    ssize_t n = ::recv(fd, chunk, sizeof chunk, 0);
    if (n <= 0) {
      fail(400);
      return;
    }
    body.append(chunk, static_cast<std::size_t>(n));
    if (body.size() > kMaxBody + kMaxHeader) {
      fail(413);
      return;
    }
  }
  body.resize(content_length);

  if (req.method == "POST") {
    std::string ct = lower(headers["content-type"]);
    if (ct.find("application/x-www-form-urlencoded") != std::string::npos) {
      for (auto& [k, v] : parse_pairs(body, true)) {
        req.form.emplace(k, v);
        req.form_all[k].push_back(std::move(v));
      }
    }
  }

  if (req.method != "GET" && req.method != "POST") {
    fail(405);
    return;
  }

  Response response;
  try {
    response = handler_(req);
  } catch (const std::exception& e) {
    response = Response::text(std::string("internal error: ") + e.what() + "\n", 500);
  } catch (...) {
    response = Response::text("internal error\n", 500);
  }
  send_response(fd, response);
  ::close(fd);
}

}  // namespace frt::web
