#include "exec.hpp"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace frt {
namespace {

struct Pipe {
  int fds[2] = {-1, -1};
  bool open() const { return fds[0] >= 0 && fds[1] >= 0; }
  void close_all() {
    if (fds[0] >= 0) close(fds[0]);
    if (fds[1] >= 0) close(fds[1]);
    fds[0] = fds[1] = -1;
  }
};

void drain(int fd, std::string* out, const std::function<void(std::string_view)>& sink) {
  char buf[8192];
  for (;;) {
    ssize_t n = read(fd, buf, sizeof buf);
    if (n < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (n == 0) break;
    out->append(buf, static_cast<std::size_t>(n));
    if (sink) sink(std::string_view(buf, static_cast<std::size_t>(n)));
  }
}

RunOutput run_impl(const std::vector<std::string>& argv, const fs::path& cwd,
                   const std::function<void(std::string_view)>& sink,
                   const EnvMap& env, bool merge_stderr) {
  RunOutput r;
  if (argv.empty() || argv.front().empty()) return r;

  Pipe pipe_out;
  if (pipe(pipe_out.fds) != 0) {
    r.out = std::strerror(errno);
    return r;
  }

  // When stderr must stay separate, send it to an anonymous temporary file
  // instead of a second pipe.  A file cannot fill up and block the child while
  // the parent is draining stdout, which keeps this loop simple and deadlock
  // free.
  FILE* err_file = nullptr;
  int err_fd = -1;
  if (!merge_stderr) {
    err_file = tmpfile();
    if (err_file != nullptr) {
      err_fd = fileno(err_file);
    } else {
      err_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
      if (err_fd < 0) {
        r.out = std::strerror(errno);
        pipe_out.close_all();
        return r;
      }
    }
  }

  pid_t pid = fork();
  if (pid < 0) {
    r.out = std::strerror(errno);
    pipe_out.close_all();
    if (err_file) fclose(err_file);
    else if (err_fd >= 0) close(err_fd);
    return r;
  }
  if (pid == 0) {
    close(pipe_out.fds[0]);
    if (dup2(pipe_out.fds[1], STDOUT_FILENO) < 0) _exit(126);
    if (merge_stderr) {
      if (dup2(pipe_out.fds[1], STDERR_FILENO) < 0) _exit(126);
    } else if (err_fd >= 0) {
      if (dup2(err_fd, STDERR_FILENO) < 0) _exit(126);
    }
    close(pipe_out.fds[1]);
    if (!cwd.empty()) {
      if (chdir(cwd.c_str()) != 0) _exit(125);
    }
    for (const auto& [k, v] : env) {
      if (k.empty() || k.find('=') != std::string::npos) continue;
      setenv(k.c_str(), v.c_str(), 1);
    }
    std::vector<char*> args;
    args.reserve(argv.size() + 1);
    for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    execvp(args[0], args.data());
    _exit(127);
  }

  close(pipe_out.fds[1]);
  pipe_out.fds[1] = -1;
  r.started = true;

  drain(pipe_out.fds[0], &r.out, sink);
  close(pipe_out.fds[0]);

  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (WIFEXITED(status)) r.exit_code = WEXITSTATUS(status);
  else if (WIFSIGNALED(status)) r.exit_code = 128 + WTERMSIG(status);

  if (!merge_stderr) {
    if (err_file != nullptr) {
      std::fflush(err_file);
      std::rewind(err_file);
      char buf[8192];
      std::size_t n;
      while ((n = std::fread(buf, 1, sizeof buf, err_file)) > 0) r.err.append(buf, n);
      std::fclose(err_file);
    } else if (err_fd >= 0) {
      close(err_fd);
    }
  }
  return r;
}

std::string first_token(const std::string& s) {
  auto sp = s.find_first_of(" \t\r\n");
  return sp == std::string::npos ? s : s.substr(0, sp);
}

}  // namespace

RunOutput run_capture(const std::vector<std::string>& argv, const fs::path& cwd,
                      const EnvMap& env) {
  return run_impl(argv, cwd, {}, env, false);
}

RunOutput run_stream(const std::vector<std::string>& argv, const fs::path& cwd,
                     const std::function<void(std::string_view)>& sink,
                     const EnvMap& env) {
  return run_impl(argv, cwd, sink, env, true);
}

std::string display_argv(const std::vector<std::string>& argv) {
  std::string out;
  for (const auto& a : argv) {
    if (!out.empty()) out += ' ';
    bool simple = !a.empty();
    for (char c : a) {
      if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '.' || c == '_' ||
            c == '-' || c == ':' || c == '=' || c == '~' || c == '+' || c == '@')) {
        simple = false;
        break;
      }
    }
    if (simple) {
      out += a;
    } else {
      out += '\'';
      for (char c : a) {
        if (c == '\'') out += "'\\''";
        else out += c;
      }
      out += '\'';
    }
  }
  return out;
}

bool has_command(const std::string& name) {
  auto r = run_capture({"sh", "-c", "command -v \"$1\" >/dev/null 2>&1", "sh", name});
  return r.exit_code == 0;
}

std::string sha256_file(const fs::path& p) {
  auto r = run_capture({"sha256sum", "--", p.string()});
  if (r.exit_code != 0) return {};
  return first_token(r.out);
}

std::string md5_file(const fs::path& p) {
  auto r = run_capture({"md5sum", "--", p.string()});
  if (r.exit_code != 0) return {};
  return first_token(r.out);
}

std::uint64_t file_size_of(const fs::path& p) {
  std::error_code ec;
  auto n = fs::file_size(p, ec);
  return ec ? 0 : static_cast<std::uint64_t>(n);
}

}  // namespace frt
