#include <unistd.h>

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "client/api.hpp"
#include "client/config.hpp"
#include "client/http.hpp"
#include "client/json_util.hpp"
#include "i18n.hpp"
#include "json.hpp"

using namespace frt;
using namespace frt::client;

namespace {

void test_json_mutable_dump() {
  Json obj = Json::make_object();
  obj["str"] = Json::make_string("a\"b\\c\n\u4e2d");
  obj["int"] = Json::make_int(-42);
  obj["uint"] = Json::make_uint(18446744073709551615ull);
  obj["num"] = Json::make_number("1.5");
  obj["bool"] = Json::make_bool(true);
  obj["null"] = Json::make_null();
  Json arr = Json::make_array();
  arr.push_back(Json::make_string("x"));
  arr.push_back(Json::make_int(7));
  obj["arr"] = std::move(arr);

  assert(obj.contains("str"));
  assert(!obj.contains("missing"));
  assert(obj.get("null")->is_null());
  assert(obj.get("int")->as_i64() == -42);
  assert(obj.get("uint")->as_u64() == 18446744073709551615ull);
  assert(obj.get("bool")->as_bool());
  assert(obj.size() == 7);
  assert(obj["arr"].size() == 2);

  const std::string dumped = obj.dump();
  Json parsed;
  std::string err;
  assert(json_parse(dumped, parsed, &err));
  const Json* str = parsed.get("str");
  assert(str && str->as_string() == "a\"b\\c\n\u4e2d");
  const Json* arrv = parsed.get("arr");
  assert(arrv && arrv->is_array() && arrv->items().size() == 2);
  assert(arrv->items()[0].as_string() == "x");
  assert(arrv->items()[1].as_i64() == 7);
  assert(parsed["bool"].as_bool());
  assert(parsed.get("null") && parsed.get("null")->is_null());
}

void test_client_helpers() {
  Json o = Json::make_object();
  o["s"] = Json::make_string("hello");
  o["b"] = Json::make_bool(true);
  o["n"] = Json::make_int(123);
  o["u"] = Json::make_uint(456);
  o["arr"] = Json::make_array();
  o["arr"].push_back(Json::make_string("a"));
  o["arr"].push_back(Json::make_string("b"));
  assert(jstr(o, "s") == "hello");
  assert(jstr(o, "missing", "fb") == "fb");
  assert(jbool(o, "b"));
  assert(jint(o, "n") == 123);
  assert(jint(o, "s", -1) == -1);
  assert(juint(o, "u") == 456);
  assert(juint(o, "s", 9) == 9);
  assert(join(jstrs(o, "arr"), ",") == "a,b");
  assert(jstrs(o, "s").empty());
}

void test_parse_api_error() {
  set_language_setting("en-US");
  ApiError err;
  assert(parse_api_error(422, "Unprocessable Entity",
                         R"({"error":{"code":"ack_required","message":"warnings need acknowledgement"}})",
                         &err));
  assert(err.status == 422);
  assert(err.code == "ack_required");
  assert(err.message == "warnings need acknowledgement");
  assert(!err.transport);

  ApiError fallback;
  assert(parse_api_error(404, "Not Found", "plain text\n", &fallback));
  assert(fallback.code == "http_error");
  assert(fallback.message.find("Not Found") != std::string::npos);
  assert(fallback.message.find("plain text") != std::string::npos);

  ApiError empty;
  assert(parse_api_error(500, "", "", &empty));
  assert(empty.code == "http_error");
  assert(!empty.message.empty());
}

void test_endpoint_and_url() {
  Endpoint ep;
  std::string err;
  assert(parse_endpoint("http://127.0.0.1:8080", &ep, &err));
  assert(!ep.unix_socket && ep.host == "127.0.0.1" && ep.port == "8080");
  assert(ep.base_path.empty());
  assert(parse_endpoint("http://[::1]:8080/prefix/", &ep, &err));
  assert(ep.host == "::1" && ep.port == "8080" && ep.base_path == "/prefix");
  assert(parse_endpoint("unix:/run/frt.sock", &ep, &err));
  assert(ep.unix_socket && ep.socket_path == "/run/frt.sock");
  assert(parse_endpoint("unix:///run/frt.sock", &ep, &err));
  assert(ep.socket_path == "/run/frt.sock");
  assert(!parse_endpoint("https://example.org", &ep, &err));
  assert(!parse_endpoint("ftp://x", &ep, &err));
  assert(!parse_endpoint("", &ep, &err));
  assert(!parse_endpoint("http:///path", &ep, &err));
  assert(!parse_endpoint("http://host?x=1", &ep, &err));

  assert(url_encode("a b/c?d&e") == "a%20b%2Fc%3Fd%26e");
  assert(url_encode("org.example.app") == "org.example.app");
}

void test_config() {
  set_language_setting("en-US");
  std::filesystem::path dir =
      std::filesystem::temp_directory_path() / ("frt-client-cfg-" + std::to_string(::getpid()));
  std::filesystem::create_directories(dir);
  const std::string path = (dir / "client.toml").string();
  {
    std::ofstream out(path);
    out << "[client]\n"
           "server = \"unix:/tmp/test.sock\"\n"
           "language = \"zh-CN\"\n"
           "notify = false\n"
           "show_unchanged = true\n";
  }
  ClientConfig cfg;
  assert(load_client_config(path, &cfg));
  assert(cfg.loaded);
  assert(cfg.server == "unix:/tmp/test.sock");
  assert(cfg.language == "zh-CN");
  assert(!cfg.notify);
  assert(cfg.show_unchanged);

  const std::string top_path = (dir / "top.toml").string();
  {
    std::ofstream out(top_path);
    out << "server = \"http://127.0.0.1:9090\"\n";
  }
  ClientConfig top;
  assert(load_client_config(top_path, &top));
  assert(top.server == "http://127.0.0.1:9090");

  const std::string bad_path = (dir / "bad.toml").string();
  {
    std::ofstream out(bad_path);
    out << "[client\nserver = \n";
  }
  ClientConfig bad;
  assert(!load_client_config(bad_path, &bad));
  assert(!bad.error.empty());

  ClientConfig missing;
  assert(!load_client_config((dir / "missing.toml").string(), &missing));
  assert(!missing.error.empty());

  std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
  test_json_mutable_dump();
  test_client_helpers();
  test_parse_api_error();
  test_endpoint_and_url();
  test_config();
  std::cout << "client unit tests passed\n";
  return 0;
}
