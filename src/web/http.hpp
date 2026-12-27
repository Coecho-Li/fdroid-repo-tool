#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "json.hpp"
#include "model.hpp"

namespace frt::web {

struct UploadedFile {
  std::string field;
  std::string filename;
  fs::path path;
  std::string content_type;
  std::uint64_t size = 0;
};

struct Request {
  std::string method;
  std::string path;  // percent-decoded, without the query string
  std::map<std::string, std::string> headers;  // lower-case names
  std::map<std::string, std::string> query;
  std::map<std::string, std::vector<std::string>> query_all;
  std::map<std::string, std::string> form;
  std::map<std::string, std::vector<std::string>> form_all;
  std::string body;
  std::string content_type;
  std::vector<UploadedFile> files;
  // Set by the HTTP layer for malformed/oversized requests.  The API handler
  // turns these into the standard JSON error envelope.
  int parse_status = 0;
  std::string parse_error;
  std::string parse_code;

  // Form values win over query values, so a POST keeps its hidden inputs even
  // when the action URL also carries a query.
  std::string param(std::string_view name, std::string def = {}) const;
  std::vector<std::string> params(std::string_view name) const;
  bool is_api() const {
    return path.rfind("/api/", 0) == 0;
  }
};

struct Response {
  int status = 200;
  std::string content_type = "text/html; charset=utf-8";
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;

  static Response html(std::string body, int status = 200);
  static Response text(std::string body, int status = 200);
  static Response json(Json body, int status = 200);
  static Response redirect(std::string location);
};

struct ServerOptions {
  std::size_t max_body_bytes = 4 * 1024 * 1024;
  std::uint64_t max_upload_bytes = 256ull * 1024 * 1024;
  std::size_t max_upload_files = 64;
  fs::path upload_tmp_dir;
};

std::string url_decode(std::string_view s, bool plus_as_space);
std::string url_encode(std::string_view s);
std::string html_escape(std::string_view s);
std::vector<std::pair<std::string, std::string>> parse_pairs(std::string_view s,
                                                             bool plus_as_space);

// A deliberately small HTTP/1.1 server: one thread per accepted connection,
// no keep-alive, and no chunked request bodies.  It is meant for a local
// administrative UI/API bound to loopback or a Unix socket.
class Server {
 public:
  using Handler = std::function<Response(const Request&)>;

  Server(std::string listen, Handler handler, ServerOptions options = {});
  ~Server();
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  bool start(std::string* error);
  void run();
  void stop();
  const std::string& url() const { return url_; }

 private:
  void handle_connection(int fd);
  void join_threads();

  std::string listen_;
  Handler handler_;
  ServerOptions options_;
  int listen_fd_ = -1;
  std::string unix_path_;
  std::string url_;
  std::atomic<bool> running_{false};
  std::mutex conn_mu_;
  std::condition_variable conn_cv_;
  std::size_t active_connections_ = 0;
};

}  // namespace frt::web
