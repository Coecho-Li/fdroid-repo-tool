#!/usr/bin/env bash
# End-to-end test for the /api/v1 server and the standalone fdroid-repo-client.
#
# Usage:
#   FRT_TEST_APK=/path/to/app.apk bash tests/integration-api.sh <fdroid-repo-tool> <fdroid-repo-client>
#
# The test is skipped (exit 0) when fdroid, apksigner, PyYAML, androguard or
# an APK is missing.
set -euo pipefail

BIN="${1:?usage: integration-api.sh <fdroid-repo-tool> <fdroid-repo-client>}"
CLIENT="${2:?usage: integration-api.sh <fdroid-repo-tool> <fdroid-repo-client>}"
APK="${FRT_TEST_APK:-}"

for tool in fdroid apksigner; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "SKIP: $tool not installed"
    exit 0
  fi
done
if [ -z "$APK" ] || [ ! -f "$APK" ]; then
  echo "SKIP: set FRT_TEST_APK to a signed APK"
  exit 0
fi
if ! python3 -c 'import yaml, androguard' >/dev/null 2>&1; then
  echo "SKIP: PyYAML/androguard not installed"
  exit 0
fi

WORK="$(mktemp -d /tmp/frt-api-it.XXXXXX)"
WEB_PID=""
cleanup() {
  if [ -n "$WEB_PID" ]; then
    kill "$WEB_PID" 2>/dev/null || true
    wait "$WEB_PID" 2>/dev/null || true
  fi
  rm -rf "$WORK"
}
trap cleanup EXIT

read -r APPID VC VN < <(python3 - "$APK" <<'PY'
import sys
try:
    from androguard.core.apk import APK
except Exception:
    from androguard.core.bytecodes.apk import APK
a = APK(sys.argv[1])
print(a.get_package(), a.get_androidversion_code(), a.get_androidversion_name())
PY
)
if [ -z "${APPID:-}" ] || [ -z "${VC:-}" ]; then
  echo "SKIP: could not read APK metadata (androguard missing?)"
  exit 0
fi
echo "== $APPID $VC ($VN)"

mkdir -p "$WORK/metadata" "$WORK/repo" "$WORK/artifacts"
cat > "$WORK/config.yml" <<EOF
repo_url: https://example.org/fdroid/repo
repo_name: API Test
repo_description: Throw-away repository used by the API test.
repo_keyalias: apitest
keystore: keystore.jks
keystorepass: testpass
keypass: testpass
keydname: CN=API, OU=Test, O=Test, L=Test, ST=Test, C=US
EOF
chmod 600 "$WORK/config.yml"
( cd "$WORK" && fdroid update --create-key >/dev/null 2>&1 )

cat > "$WORK/metadata/$APPID.yml" <<EOF
# metadata kept by the API test
Categories:
  - Testing
Name: API Test App
Summary: Test application
Description: Test application for the API integration test.
License: MIT
SourceCode: https://example.org/src
Builds:
  - versionCode: $VC
    versionName: '$VN'
EOF
cp "$WORK/metadata/$APPID.yml" "$WORK/original.yml"
cp "$APK" "$WORK/artifacts/app-signed.apk"

cat > "$WORK/fdroid-repo.toml" <<TOML
version = 1
default_repo = "it"
[paths]
artifacts = "$WORK/artifacts"
scan_depth = 3
[policy]
metadata = "error"
metadata_fields = "warn"
signature = "error"
unsigned_apk = "error"
signer_mismatch = "error"
downgrade = "error"
duplicate = "error"
debuggable = "error"
file_name = "warn"
target_sdk = "warn"
metadata_build = "warn"
allow_replace = false
create_metadata = false
auto_icon = false
[web]
listen = "127.0.0.1:0"
max_upload_mb = 64
max_upload_files = 8
[[repo]]
name = "it"
base = "$WORK"
TOML

cat > "$WORK/api_http.py" <<'PY'
import http.client, json, os, socket, sys, urllib.parse

method, path, expected = sys.argv[1], sys.argv[2], int(sys.argv[3])
raw_body = None if (len(sys.argv) < 5 or sys.argv[4] == "-") else sys.argv[4]
if raw_body is not None and raw_body.startswith("@"):
    body = open(raw_body[1:], "rb").read()
elif raw_body is not None:
    body = raw_body.encode()
else:
    body = None
ctype = None if (len(sys.argv) < 6 or sys.argv[5] == "-") else sys.argv[5]

unix = os.environ.get("FRT_API_UNIX")
url = os.environ.get("FRT_API_SERVER", "")
if url:
    u = urllib.parse.urlsplit(url)
    host = u.hostname
    port = u.port or 80
    prefix = u.path.rstrip("/")
else:
    host, port, prefix = "localhost", None, ""

class UnixConnection(http.client.HTTPConnection):
    def __init__(self, sock_path):
        super().__init__("localhost")
        self.sock_path = sock_path
    def connect(self):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(self.sock_path)

conn = UnixConnection(unix) if unix else http.client.HTTPConnection(host, port, timeout=10)
headers = {}
if body is not None:
    headers["Content-Type"] = ctype or "application/json"
conn.request(method, prefix + path, body=body, headers=headers)
resp = conn.getresponse()
data = resp.read().decode("utf-8", "replace")
parsed = None
try:
    parsed = json.loads(data)
except Exception:
    parsed = data
out = {
    "status": resp.status,
    "allow": resp.getheader("Allow") or "",
    "location": resp.getheader("Location") or "",
    "body": parsed,
}
with open(os.environ["FRT_API_OUT"], "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False)
if resp.status != expected:
    sys.stderr.write(f"HTTP {method} {path}: expected {expected}, got {resp.status}: {data[:500]}\n")
    sys.exit(1)
PY

api() {
  local method="$1" path="$2" expected="$3" body="${4:--}" ctype="${5:--}"
  FRT_API_OUT="$WORK/resp.json" python3 "$WORK/api_http.py" "$method" "$path" "$expected" "$body" "$ctype"
}

assert_resp() {
  python3 - "$WORK/resp.json" "$@" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
expr = sys.argv[2]
args = sys.argv[3:]
body = d["body"]
if not eval(expr, {"d": d, "b": body, "allow": d["allow"], "loc": d["location"], "args": args}):
    raise SystemExit(f"assertion failed: {expr}\nresponse: {json.dumps(d, ensure_ascii=False)[:2000]}")
PY
}

start_web() {
  local listen="$1"
  "$BIN" web --config "$WORK/fdroid-repo.toml" --listen "$listen" >"$WORK/web.log" 2>&1 &
  WEB_PID=$!
  local i
  if [[ "$listen" == unix:* ]]; then
    local sock="${listen#unix:}"
    for i in $(seq 1 100); do
      [ -S "$sock" ] && return 0
      sleep 0.1
    done
    echo "server socket did not appear:" >&2
    cat "$WORK/web.log" >&2
    return 1
  fi
  for i in $(seq 1 100); do
    if FRT_API_SERVER="http://$listen" FRT_API_OUT="$WORK/resp.json" \
        python3 "$WORK/api_http.py" GET /api/v1/health 200 >/dev/null 2>&1; then
      return 0
    fi
    sleep 0.1
  done
  echo "server did not become healthy:" >&2
  cat "$WORK/web.log" >&2
  return 1
}

stop_web() {
  if [ -n "$WEB_PID" ]; then
    kill "$WEB_PID" 2>/dev/null || true
    wait "$WEB_PID" 2>/dev/null || true
    WEB_PID=""
  fi
}

PORT=$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)
export FRT_API_SERVER="http://127.0.0.1:$PORT"
export FRT_API_OUT="$WORK/resp.json"
export FDROID_REPO_SERVER="$FRT_API_SERVER"
start_web "127.0.0.1:$PORT"
echo "== server up at $FDROID_REPO_SERVER"

# ---- HTML pages smoke ------------------------------------------------------
echo "== HTML pages"
python3 - "$FDROID_REPO_SERVER" <<'PY'
import sys, urllib.request
base = sys.argv[1]
for path in ["/", "/sources", "/upload", "/checks", "/preflight", "/verify",
             "/repo", "/jobs", "/settings", "/new"]:
    with urllib.request.urlopen(base + path, timeout=10) as r:
        body = r.read().decode("utf-8", "replace")
        assert r.status == 200 and "<!doctype html>" in body and "</html>" in body, (path, r.status)

# Daemon language is chosen by the requester, not the server locale.
def lang_of(url, headers=None):
    req = urllib.request.Request(url, headers=headers or {})
    with urllib.request.urlopen(req, timeout=10) as r:
        body = r.read().decode("utf-8", "replace")
        return 'lang="zh-CN"' if 'lang="zh-CN"' in body else (
            'lang="en"' if 'lang="en"' in body else "")
assert lang_of(base + "/", {"Accept-Language": "en-US,en;q=0.9"}) == 'lang="en"'
assert lang_of(base + "/", {"Accept-Language": "zh-CN,zh;q=0.9,en;q=0.8"}) == 'lang="zh-CN"'
assert lang_of(base + "/?lang=zh-CN", {"Accept-Language": "en-US"}) == 'lang="zh-CN"'
assert lang_of(base + "/?lang=en-US", {"Accept-Language": "zh-CN"}) == 'lang="en"'
PY

# ---- raw API conventions ---------------------------------------------------
echo "== API conventions"
api GET /api/v1/health 200
assert_resp 'b["ok"] is True'
api GET /api/v1/info 200
assert_resp 'b["api_version"] == 1 and b["name"] == "fdroid-repo-tool" and b["repo"]["name"] == "it"'
assert_resp 'b["limits"]["max_upload_bytes"] == 64 * 1024 * 1024 and b["limits"]["max_files"] == 8'
api POST /api/v1/info 405 '{}'
assert_resp 'b["error"]["code"] == "method_not_allowed" and allow == "GET"'
api DELETE /api/v1/previews 405
assert_resp 'b["error"]["code"] == "method_not_allowed" and "POST" in allow and "GET" in allow'
api GET /api/v1/nope 404
assert_resp 'b["error"]["code"] == "not_found"'
api GET /api/v1/apps/nope 400
assert_resp 'b["error"]["code"] == "invalid_argument"'
api GET /api/v1/apps/org.example.missing 404
assert_resp 'b["error"]["code"] == "app_not_found"'
api GET /api/v1/uploads/up-missing 404
assert_resp 'b["error"]["code"] == "upload_not_found"'
api GET /api/v1/previews/pv-missing 404
assert_resp 'b["error"]["code"] == "preview_not_found"'
api GET /api/v1/jobs/job-missing 404
assert_resp 'b["error"]["code"] == "job_not_found"'
api POST /api/v1/uploads 415 'x' 'text/plain'
assert_resp 'b["error"]["code"] == "unsupported_media_type"'
api POST "/api/v1/apps/$APPID/metadata" 415 'x' 'text/plain'
assert_resp 'b["error"]["code"] == "unsupported_media_type"'
api PUT "/api/v1/apps/$APPID/metadata" 400 '{"name":' 'application/json'
assert_resp 'b["error"]["code"] == "invalid_json"'
api PUT "/api/v1/apps/$APPID/metadata" 400 '[1,2]' 'application/json'
assert_resp 'b["error"]["code"] == "invalid_request"'
api PUT "/api/v1/apps/$APPID/metadata" 415 '{}' 'text/plain'
assert_resp 'b["error"]["code"] == "unsupported_media_type"'
api PUT "/api/v1/apps/$APPID/metadata" 400 '{"name":123}' 'application/json'
assert_resp 'b["error"]["code"] == "invalid_argument"'
python3 - "$WORK/big.json" <<'PY'
import sys
open(sys.argv[1], "w").write('{"description":"' + "x" * (1024 * 1024) + '"}')
PY
api PUT "/api/v1/apps/$APPID/metadata" 413 "@$WORK/big.json" 'application/json'
assert_resp 'b["error"]["code"] == "request_too_large"'
api POST /api/v1/uploads 400 '--x--' 'multipart/form-data; boundary=x'
assert_resp 'b["error"]["code"] == "no_files"'
# Default max_files is configured to 8; exceeding it is rejected.
python3 - "$WORK/many.txt" <<'PY'
import sys
b = "b"
parts = []
for i in range(9):
    parts.append(f"--{b}\r\nContent-Disposition: form-data; name=\"files\"; filename=\"f{i}.apk\"\r\n\r\nx\r\n")
parts.append(f"--{b}--\r\n")
open(sys.argv[1], "w").write("".join(parts))
PY
api POST /api/v1/uploads 400 "@$WORK/many.txt" 'multipart/form-data; boundary=b'
assert_resp 'b["error"]["code"] == "too_many_files"'

# ---- client basics, JSON errors and exit codes ----------------------------
echo "== client info/repos/apps"
"$CLIENT" --non-interactive info > "$WORK/info.json"
python3 - "$WORK/info.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["api_version"] == 1 and d["repo"]["name"] == "it", d
assert d["version"], d
PY
"$CLIENT" --non-interactive repos | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["active"]=="it" and d["repos"][0]["name"]=="it",d'
"$CLIENT" --non-interactive apps | python3 -c 'import json,sys; d=json.load(sys.stdin); assert len(d["apps"])==1 and d["apps"][0]["appid"]==sys.argv[1],d' "$APPID"
"$CLIENT" --non-interactive app "$APPID" > "$WORK/app.json"
python3 - "$WORK/app.json" "${APPID}" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["appid"] == sys.argv[2] and d["metadata"]["name"] == "API Test App", d
assert d["apks"] and d["apks"][0]["ok"], d
PY

set +e
"$CLIENT" --non-interactive app org.example.missing >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 5 ] || { echo "expected rc=5, got $RC"; cat "$WORK/err.json"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="app_not_found" and d["error"]["status"]==404,d' "$WORK/err.json"
set +e
"$CLIENT" --non-interactive app nope >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 5 ] || { echo "expected rc=5, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="invalid_argument" and d["error"]["status"]==400,d' "$WORK/err.json"
set +e
"$CLIENT" --non-interactive --bad-option >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 4 ] || { echo "expected rc=4, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="usage_error",d' "$WORK/err.json"
set +e
"$CLIENT" --non-interactive --lang xx info >/dev/null 2>&1
RC=$?
set -e
[ "$RC" -eq 4 ] || { echo "expected rc=4 for bad lang, got $RC"; exit 1; }
set +e
"$CLIENT" --non-interactive --config "$WORK/missing.toml" info >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 3 ] || { echo "expected rc=3, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="config_error",d' "$WORK/err.json"
set +e
"$CLIENT" --non-interactive --server http://127.0.0.1:1 info >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 6 ] || { echo "expected rc=6, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="network_error",d' "$WORK/err.json"
set +e
"$CLIENT" --non-interactive app >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 4 ] || { echo "expected rc=4 for missing app id, got $RC"; exit 1; }
"$CLIENT" --version | grep -q '^fdroid-repo-client '

# ---- metadata --------------------------------------------------------------
echo "== metadata"
"$CLIENT" --non-interactive metadata show "$APPID" | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["name"]=="API Test App" and d["exists"],d'
"$CLIENT" --non-interactive metadata edit "$APPID" --summary "Updated summary" --categories "Testing, Internet" > "$WORK/meta.json"
python3 - "$WORK/meta.json" "$WORK/metadata/$APPID.yml" <<'PY'
import json, sys, yaml
d = json.load(open(sys.argv[1]))
assert d["summary"] == "Updated summary", d
assert d["categories"] == ["Testing", "Internet"], d
y = yaml.safe_load(open(sys.argv[2], encoding="utf-8"))
assert y["Builds"] and y["License"] == "MIT", y
PY
cat > "$WORK/uploaded.yml" <<EOF
# uploaded comment kept
Name: Uploaded Name
Summary: Uploaded summary
License: MIT
Categories: [Testing]
CustomField: keep-me
Builds:
  - versionCode: $VC
    versionName: '$VN'
EOF
"$CLIENT" --non-interactive metadata upload "$APPID" "$WORK/uploaded.yml" > "$WORK/meta.json"
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["name"]=="Uploaded Name" and d["summary"]=="Uploaded summary",d' "$WORK/meta.json"
cmp "$WORK/uploaded.yml" "$WORK/metadata/$APPID.yml"
cat > "$WORK/bad.yml" <<'EOF'
Name: [unterminated
EOF
set +e
"$CLIENT" --non-interactive metadata upload "$APPID" "$WORK/bad.yml" >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 5 ] || { echo "expected rc=5 for invalid metadata, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="invalid_metadata",d' "$WORK/err.json"
cmp "$WORK/uploaded.yml" "$WORK/metadata/$APPID.yml"
# Non-mapping YAML is also rejected.
printf -- "- a\n- b\n" > "$WORK/list.yml"
set +e
"$CLIENT" --non-interactive metadata upload "$APPID" "$WORK/list.yml" >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 5 ] || { echo "expected rc=5 for list yaml, got $RC"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="invalid_metadata",d' "$WORK/err.json"
cmp "$WORK/uploaded.yml" "$WORK/metadata/$APPID.yml"
cp "$WORK/original.yml" "$WORK/metadata/$APPID.yml"

# ---- upload, preview, publish confirmation and publish --------------------
echo "== upload via client"
"$CLIENT" --non-interactive upload "$APK" > "$WORK/upload.json"
python3 - "$WORK/upload.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["upload_id"] and d["job"]["state"] == "done" and d["job"]["ok"], d
assert d["upload"]["status"] == "ready" and d["upload"]["apks"], d
PY
UP=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["upload_id"])' "$WORK/upload.json")
"$CLIENT" --non-interactive uploads | python3 -c 'import json,sys; d=json.load(sys.stdin); assert any(u["id"]==sys.argv[1] and u["status"]=="ready" for u in d["uploads"]),d' "$UP"
"$CLIENT" --non-interactive upload-show "$UP" | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["id"]==sys.argv[1] and len(d["files"])==1,d' "$UP"
# Previews of a scanning upload are not possible; unknown upload is 404.
api GET "/api/v1/uploads/$UP" 200
assert_resp 'b["status"] == "ready" and len(b["apks"]) == 1'

echo "== preview"
"$CLIENT" --non-interactive preview "$UP" > "$WORK/preview.json"
python3 - "$WORK/preview.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["id"] and not d["blocked"] and not d["needs_ack"] and not d["replace"], d
assert d["plan_ok"] and d["confirm_text"] == "it", d
assert d["full_repo_update"] is True, d
assert d["diff"]["added"] >= 1 and d["checks"]["blocks"] == 0, d
PY
PV=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' "$WORK/preview.json")
"$CLIENT" --non-interactive preview show "$PV" | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["id"]==sys.argv[1] and d["apks"],d' "$PV"

# Client-side confirmation gate: --yes missing exits 2 and keeps the preview.
set +e
"$CLIENT" --non-interactive publish --preview "$PV" >/dev/null 2> "$WORK/err.json"
RC=$?
set -e
[ "$RC" -eq 2 ] || { echo "expected rc=2 without --yes, got $RC"; cat "$WORK/err.json"; exit 1; }
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="confirmation_required",d' "$WORK/err.json"
api GET "/api/v1/previews/$PV" 200
# Dry-run JSON outputs the preview and keeps it.
"$CLIENT" --non-interactive publish --preview "$PV" --dry-run > "$WORK/dry.json"
python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["id"]==sys.argv[2],d' "$WORK/dry.json" "$PV"
api GET "/api/v1/previews/$PV" 200

echo "== publish"
"$CLIENT" --non-interactive publish --preview "$PV" --yes --ack > "$WORK/pub.json"
python3 - "$WORK/pub.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["job"]["state"] == "done" and d["job"]["ok"], d
assert d["job"]["rolled_back"] is False, d
PY
api GET "/api/v1/previews/$PV" 404
assert_resp 'b["error"]["code"] == "preview_not_found"'
"$BIN" verify --config "$WORK/fdroid-repo.toml"
"$CLIENT" --non-interactive app "$APPID" | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["published"] and d["latest_published_version_code"]==int(sys.argv[1]),d' "$VC"

# ---- replace/ack confirmation gate with a second signing key --------------
echo "== replace/ack confirmation gate"
ALT_OK=0
if command -v keytool >/dev/null 2>&1; then
  rm -f "$WORK/alt.jks"
  if keytool -genkeypair -keystore "$WORK/alt.jks" -storepass testpass -keypass testpass \
      -alias alt -keyalg RSA -keysize 2048 -validity 365 \
      -dname "CN=Alt, OU=Test, O=Test, L=Test, ST=Test, C=US" >/dev/null 2>&1 &&
    apksigner sign --ks "$WORK/alt.jks" --ks-pass pass:testpass --key-pass pass:testpass \
      --out "$WORK/alt.apk" "$APK" >/dev/null 2>&1; then
    ALT_SHA=$(apksigner verify --print-certs "$WORK/alt.apk" | awk -F': ' '/SHA-256 digest/{gsub(/:/, "", $2); print tolower($2); exit}')
    if [ -n "$ALT_SHA" ]; then
      ALT_OK=1
      python3 - "$WORK/metadata/$APPID.yml" "$ALT_SHA" "$WORK/original.yml" <<'PY'
import sys, yaml
meta = yaml.safe_load(open(sys.argv[3], encoding="utf-8"))
meta["AllowedAPKSigningKeys"] = [sys.argv[2]]
with open(sys.argv[1], "w", encoding="utf-8") as f:
    yaml.safe_dump(meta, f, sort_keys=False)
PY
    fi
  fi
fi
if [ "$ALT_OK" = 1 ]; then
  sed -i 's/allow_replace = false/allow_replace = true/' "$WORK/fdroid-repo.toml"
  stop_web
  start_web "127.0.0.1:$PORT"
  "$CLIENT" --non-interactive upload "$WORK/alt.apk" > "$WORK/upload2.json"
  UP2=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["upload_id"])' "$WORK/upload2.json")
  api POST "/api/v1/uploads/$UP2/previews" 201 '{}'
  assert_resp 'b["replace"] is True and b["needs_ack"] is True and b["blocked"] is False and b["confirm_text"] == "it"'
  PV2=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["body"]["id"])' "$WORK/resp.json")
  api POST "/api/v1/previews/$PV2/publish" 422 '{}'
  assert_resp 'b["error"]["code"] == "ack_required"'
  api POST "/api/v1/previews/$PV2/publish" 422 '{"ack":true}'
  assert_resp 'b["error"]["code"] == "confirmation_required" and b["error"]["details"]["required"] == "it"'
  api POST "/api/v1/previews/$PV2/publish" 422 '{"ack":true,"typed":"wrong"}'
  assert_resp 'b["error"]["code"] == "confirmation_required"'
  api GET "/api/v1/previews/$PV2" 200
  # Client gate exits 2 without --typed and keeps the preview.
  set +e
  "$CLIENT" --non-interactive publish --preview "$PV2" --ack --yes >/dev/null 2> "$WORK/err.json"
  RC=$?
  set -e
  [ "$RC" -eq 2 ] || { echo "expected rc=2 for missing --typed, got $RC"; cat "$WORK/err.json"; exit 1; }
  python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["error"]["code"]=="confirmation_required",d' "$WORK/err.json"
  api GET "/api/v1/previews/$PV2" 200
  "$CLIENT" --non-interactive publish --preview "$PV2" --ack --typed it --yes > "$WORK/pub2.json"
  python3 - "$WORK/pub2.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["job"]["state"] == "done" and d["job"]["ok"], d
PY
else
  echo "SKIP: keytool/apksigner could not produce a replacement APK"
fi

# ---- rescan job ------------------------------------------------------------
echo "== rescan job"
api POST /api/v1/rescan 202 '{}'
RESCAN_JOB=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["body"]["job_id"])' "$WORK/resp.json")
"$CLIENT" --non-interactive job "$RESCAN_JOB" --follow | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["kind"]=="rescan" and d["state"]=="done" and d["ok"],d'
api GET "/api/v1/apps?rescan=1" 200
assert_resp 'b["repo"] == "it" and len(b["apps"]) == 1'

# ---- Unix socket transport -------------------------------------------------
echo "== unix socket"
stop_web
SOCK="$WORK/web.sock"
start_web "unix:$SOCK"
export FRT_API_UNIX="$SOCK"
unset FRT_API_SERVER
api GET /api/v1/health 200
assert_resp 'b["ok"] is True'
"$CLIENT" --non-interactive --server "unix:$SOCK" info | python3 -c 'import json,sys; d=json.load(sys.stdin); assert d["api_version"]==1,d'
# Socket is removed when the server exits.
stop_web
if [ -e "$SOCK" ]; then
  echo "unix socket was not removed on shutdown" >&2
  exit 1
fi

echo "PASS"
