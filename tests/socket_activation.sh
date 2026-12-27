#!/usr/bin/env bash
# Smoke-test systemd socket activation (LISTEN_FDS) and --lang localization.
set -euo pipefail

BIN="${1:?usage: socket_activation.sh <fdroid-repo-tool>}"

# --lang must apply before help is rendered, even under LANG=C.
out=$(LANG=C "$BIN" --lang zh-CN --help)
case "$out" in
  *用法：*) ;;
  *) echo "--lang zh-CN did not localize --help" >&2; exit 1 ;;
esac
case "$out" in
  Usage:*) echo "--lang zh-CN help is still English" >&2; exit 1 ;;
esac

python3 - "$BIN" <<'PY'
import os, signal, socket, subprocess, sys, tempfile, time

binp = sys.argv[1]
work = tempfile.mkdtemp(prefix="frt-sd-")
cfg = os.path.join(work, "config.toml")
subprocess.run(
    [binp, "init", "--config", cfg, "--base", os.path.join(work, "repo"), "--repo", "test"],
    check=True, stdout=subprocess.DEVNULL,
)
sock_path = os.path.join(work, "web.sock")
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
orig = s.fileno()
if orig != 3:
    os.dup2(orig, 3)
    s.detach()
    os.close(orig)
    s = socket.socket(fileno=3)
s.bind(sock_path)
s.listen(16)
env = os.environ.copy()
env["LISTEN_FDS"] = "1"
p = subprocess.Popen(
    ["bash", "-c", 'LISTEN_PID=$$ exec "$@"', "sh", binp, "web",
     "--config", cfg, "--lang", "zh-CN"],
    pass_fds=(3,), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
)
s.close()
try:
    time.sleep(0.4)
    c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    c.settimeout(5)
    c.connect(sock_path)
    c.sendall(b"GET /api/v1/health HTTP/1.1\r\nHost: localhost\r\n\r\n")
    data = b""
    while True:
        chunk = c.recv(4096)
        if not chunk:
            break
        data += chunk
    c.close()
    assert b'"ok":true' in data, data
    # The inherited socket belongs to systemd and must not be unlinked.
    assert os.path.exists(sock_path), "inherited socket path was removed"
finally:
    p.send_signal(signal.SIGTERM)
    try:
        out, err = p.communicate(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
        out, err = p.communicate()
    if p.returncode != 0:
        raise SystemExit(f"server exited {p.returncode}: {out} {err}")
PY
echo "socket activation smoke passed"
