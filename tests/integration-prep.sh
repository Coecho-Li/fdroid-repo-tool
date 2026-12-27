#!/usr/bin/env bash
# End-to-end test for the pre-update preparation path: no metadata file and
# no launcher icon yet.  The tool should derive a metadata skeleton from the
# APK, extract the launcher icon into metadata/<appid>/en-US/icon.png, then
# let fdroid update publish a signed index that contains the icon.
#
# Usage:
#   FRT_TEST_APK=/path/to/app.apk bash tests/integration-prep.sh ./build/fdroid-repo-tool
#
# Skipped (exit 0) when fdroid, apksigner, PyYAML, androguard, Pillow or an APK
# is missing.
set -euo pipefail

BIN="${1:?usage: integration-prep.sh <fdroid-repo-tool>}"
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
if ! python3 -c 'import yaml, androguard, PIL' >/dev/null 2>&1; then
  echo "SKIP: PyYAML/androguard/Pillow not installed"
  exit 0
fi

WORK="$(mktemp -d /tmp/frt-prep.XXXXXX)"
cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT

read -r APPID VC VN LABEL < <(python3 - "$APK" <<'PY'
import sys
try:
    from androguard.core.apk import APK
except Exception:
    from androguard.core.bytecodes.apk import APK
a = APK(sys.argv[1])
label = (a.get_app_name() or "").replace("\n", " ")
print(a.get_package(), a.get_androidversion_code(), a.get_androidversion_name(), label or "App")
PY
)

if [ -z "${APPID:-}" ] || [ -z "${VC:-}" ]; then
  echo "SKIP: could not read APK metadata (androguard missing?)"
  exit 0
fi

echo "== preparing repo for $APPID $VC ($VN)"
mkdir -p "$WORK/metadata" "$WORK/repo" "$WORK/artifacts"

cat > "$WORK/config.yml" <<'YAML'
repo_url: https://example.org/fdroid/repo
repo_name: Preparation Test
repo_description: Throw-away repository used by fdroid-repo-tool tests.
repo_keyalias: prep
keystore: keystore.jks
keystorepass: testpass
keypass: testpass
keydname: CN=Preparation, OU=Test, O=Test, L=Test, ST=Test, C=US
YAML
chmod 600 "$WORK/config.yml"

( cd "$WORK" && fdroid update --create-key >/dev/null 2>&1 )

cp "$APK" "$WORK/artifacts/app-signed.apk"

cat > "$WORK/fdroid-repo.toml" <<TOML
version = 1
default_repo = "prep"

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
create_metadata = true
auto_icon = true

[[repo]]
name = "prep"
base = "$WORK"
TOML

echo "== check"
"$BIN" check --config "$WORK/fdroid-repo.toml" --all

echo "== release --dry-run leaves metadata and icon untouched"
"$BIN" release --config "$WORK/fdroid-repo.toml" --all --dry-run
python3 - "$WORK" "$APPID" <<'PY'
import os, sys
work, appid = sys.argv[1], sys.argv[2]
assert not os.path.exists(os.path.join(work, "metadata", appid + ".yml"))
assert not os.path.exists(os.path.join(work, "metadata", appid, "en-US", "icon.png"))
PY

echo "== release"
"$BIN" release --config "$WORK/fdroid-repo.toml" --all --yes

echo "== verify"
"$BIN" verify --config "$WORK/fdroid-repo.toml"

echo "== preparation assertions"
python3 - "$WORK" "$APPID" "$VC" "$VN" <<'PY'
import hashlib, json, os, sys, yaml
work, appid, vc, vn = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
meta_path = os.path.join(work, "metadata", appid + ".yml")
with open(meta_path, encoding="utf-8") as f:
    meta = yaml.safe_load(f)
assert isinstance(meta, dict), meta
assert meta.get("Name"), meta
assert meta.get("CurrentVersionCode") == vc, meta
assert any(int(b.get("versionCode", 0)) == vc for b in meta.get("Builds", [])), meta
assert "License" not in meta, meta

icon = os.path.join(work, "metadata", appid, "en-US", "icon.png")
assert os.path.exists(icon), icon
raw = open(icon, "rb").read()
assert raw[:8] == b"\x89PNG\r\n\x1a\n", "extracted icon is not a PNG"

idx_path = os.path.join(work, "repo", "index-v2.json")
idx = json.load(open(idx_path, encoding="utf-8"))
pkg = idx["packages"][appid]
entry = pkg["metadata"].get("icon", {}).get("en-US")
assert entry, pkg["metadata"]
published_icon = os.path.join(work, "repo", entry["name"].lstrip("/"))
assert os.path.exists(published_icon), published_icon
icon_bytes = open(published_icon, "rb").read()
assert hashlib.sha256(icon_bytes).hexdigest() == entry["sha256"]
assert len(icon_bytes) == entry["size"]

entry_json = json.load(open(os.path.join(work, "repo", "entry.json"), encoding="utf-8"))
assert entry_json["index"]["name"] == "/index-v2.json"
index_bytes = open(idx_path, "rb").read()
assert hashlib.sha256(index_bytes).hexdigest() == entry_json["index"]["sha256"]
assert os.path.exists(os.path.join(work, "repo", "entry.jar"))
print("metadata skeleton, icon and entry.json OK")
PY

echo "PASS"
