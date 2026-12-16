#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace frt::web {

struct Request {
  std::string method;
  std::string path;  // percent-decoded, without the query string
  std::map<std::string, std::string> headers;  // lower-case names
  std::map<std::string, std::string> query;
  std::map<std::string, std::vector<std::string>> query_all;
  std::map<std::string, std::string> form;
  std::map<std::string, std::vector<std::string>> form_all;

  // Form values win over query values, so a POST keeps its hidden inputs even
  // when the action URL also carries a query.
  std::string param(std::string_view name, std::string def = {}) const;
  std::vector<std::string> params(std::string_view name) const;
};

struct Response {
  int status = 200;
  std::string content_type = "text/html; charset=utf-8";
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;

  static Response html(std::string body, int status = 200);
  static Response text(std::string body, int status = 200);
  static Response redirect(std::string location);
};

std::string url_decode(std::string_view s, bool plus_as_space);
std::string url_encode(std::string_view s);
std::string html_escape(std::string_view s);
std::vector<std::pair<std::string, std::string>> parse_pairs(std::string_view s,
                                                             bool plus_as_space);

// A deliberately small HTTP/1.1 server: one thread per accepted connection,
// no keep-alive, and no chunked request bodies.  It is meant for a local
// administrative UI bound to 127.0.0.1.
class Server {
 public:
  using Handler = std::function<Response(const Request&)>;

  Server(std::string listen, Handler handler);
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  bool start(std::string* error);
  void run();
  void stop();
  const std::string& url() const { return url_; }

 private:
  void handle_connection(int fd);

  std::string listen_;
  Handler handler_;
  int listen_fd_ = -1;
  std::string url_;
  std::atomic<bool> running_{false};
};

}  // namespace frt::web
