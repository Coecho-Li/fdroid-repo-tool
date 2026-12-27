#!/usr/bin/env bash
# End-to-end test: build a throw-away fdroid repository, publish a real APK
# through fdroid-repo-tool, then read index-v2.json directly to confirm the
# result.
#
# Usage:
#   FRT_TEST_APK=/path/to/app.apk ctest -R integration --output-on-failure
#
# The test is skipped (exit 0) when fdroid/fdroidserver or an APK is missing.
set -euo pipefail

BIN="${1:?usage: integration.sh <fdroid-repo-tool>}"
APK="${FRT_TEST_APK:-}"

if ! command -v fdroid >/dev/null 2>&1; then
  echo "SKIP: fdroid not installed"
  exit 0
fi
if [ -z "$APK" ] || [ ! -f "$APK" ]; then
  echo "SKIP: set FRT_TEST_APK to a signed APK"
  exit 0
fi
if ! command -v apksigner >/dev/null 2>&1; then
  echo "SKIP: apksigner not installed"
  exit 0
fi
if ! python3 -c 'import yaml' >/dev/null 2>&1; then
  echo "SKIP: PyYAML not installed"
  exit 0
fi

WORK="$(mktemp -d /tmp/frt-it.XXXXXX)"
cleanup() { rm -rf "$WORK"; }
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
repo_name: Integration Test
repo_description: Throw-away repository used by fdroid-repo-tool tests.
repo_keyalias: integration
keystore: keystore.jks
keystorepass: testpass
keypass: testpass
keydname: CN=Integration, OU=Test, O=Test, L=Test, ST=Test, C=US
EOF

# Generate the repository signing key.  fdroid creates keystore.jks in $WORK.
( cd "$WORK" && fdroid update --create-key >/dev/null 2>&1 )

cat > "$WORK/metadata/$APPID.yml" <<EOF
Categories:
  - Testing
Name: Integration Test App
Summary: Test application
Description: Test application published by an automated test.
License: MIT
SourceCode: https://example.org/src
Builds:
  - versionCode: $VC
    versionName: '$VN'
EOF

# Deliberately stage under a build-pipeline style name, not the canonical name.
cp "$APK" "$WORK/artifacts/app-signed.apk"

cat > "$WORK/fdroid-repo.toml" <<EOF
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

[[repo]]
name = "it"
base = "$WORK"
EOF

echo "== scan --json"
"$BIN" scan --config "$WORK/fdroid-repo.toml" --json > "$WORK/scan.json"
python3 - "$WORK/scan.json" "$APPID" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert any(a["appid"] == sys.argv[2] for a in d["apps"]), d
PY

echo "== check"
"$BIN" check --config "$WORK/fdroid-repo.toml" --all

echo "== release --dry-run"
"$BIN" release --config "$WORK/fdroid-repo.toml" --all --dry-run

echo "== release"
"$BIN" release --config "$WORK/fdroid-repo.toml" --all --yes

echo "== verify"
"$BIN" verify --config "$WORK/fdroid-repo.toml"

echo "== index assertions"
python3 - "$WORK" "$APPID" "$VC" <<'PY'
import hashlib, json, os, sys
work, appid, vc = sys.argv[1], sys.argv[2], int(sys.argv[3])
idx = json.load(open(os.path.join(work, "repo", "index-v2.json")))
pkg = idx["packages"][appid]
# index-v2 keys versions by the APK hash, so locate the version by versionCode.
matches = [v for v in pkg["versions"].values()
           if v.get("manifest", {}).get("versionCode") == vc]
assert len(matches) == 1, (vc, pkg["versions"].keys())
ver = matches[0]
name = ver["file"]["name"].lstrip("/")
path = os.path.join(work, "repo", name)
data = open(path, "rb").read()
assert hashlib.sha256(data).hexdigest() == ver["file"]["sha256"]
assert len(data) == ver["file"]["size"]
assert pkg["metadata"]["preferredSigner"]
assert ver["manifest"]["signer"]["sha256"]
assert os.path.exists(os.path.join(work, "repo", "index-v1.jar"))

entry = json.load(open(os.path.join(work, "repo", "entry.json")))
assert entry["index"]["name"] == "/index-v2.json"
index_bytes = open(os.path.join(work, "repo", "index-v2.json"), "rb").read()
assert hashlib.sha256(index_bytes).hexdigest() == entry["index"]["sha256"]
assert os.path.exists(os.path.join(work, "repo", "entry.jar"))

# When the tool extracted a localized icon, fdroid update must have ingested it.
local_icon = os.path.join(work, "metadata", appid, "en-US", "icon.png")
if os.path.exists(local_icon):
    icon = pkg["metadata"].get("icon", {}).get("en-US")
    assert icon, pkg["metadata"]
    icon_path = os.path.join(work, "repo", icon["name"].lstrip("/"))
    icon_bytes = open(icon_path, "rb").read()
    assert hashlib.sha256(icon_bytes).hexdigest() == icon["sha256"]
    assert len(icon_bytes) == icon["size"]
print("index-v2.json OK:", name, len(data), "bytes")
PY

echo "PASS"
