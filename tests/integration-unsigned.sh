#!/usr/bin/env bash
# End-to-end test for the unsigned-APK path: strip the signature from a real
# APK, let fdroid-repo-tool stage it in unsigned/ and call `fdroid publish`,
# then verify the signed result through index-v2.json.
#
# Usage:
#   FRT_TEST_APK=/path/to/app.apk bash tests/integration-unsigned.sh ./build/fdroid-repo-tool
#
# The test is skipped (exit 0) when fdroid/fdroidserver, an APK, apksigner,
# PyYAML, androguard, zip or unzip are missing.
set -euo pipefail

BIN="${1:?usage: integration-unsigned.sh <fdroid-repo-tool>}"
APK="${FRT_TEST_APK:-}"

for tool in fdroid apksigner zip unzip; do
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

WORK="$(mktemp -d /tmp/frt-us.XXXXXX)"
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
  echo "SKIP: could not read APK metadata"
  exit 0
fi

echo "== $APPID $VC ($VN) unsigned"

mkdir -p "$WORK/metadata" "$WORK/repo" "$WORK/artifacts"

cat > "$WORK/config.yml" <<EOF
repo_url: https://example.org/fdroid/repo
repo_name: Unsigned Integration Test
repo_description: Throw-away repository used by fdroid-repo-tool tests.
repo_keyalias: integration
keystore: keystore.jks
keystorepass: testpass
keypass: testpass
keydname: CN=Integration, OU=Test, O=Test, L=Test, ST=Test, C=US
EOF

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

# Rebuild the archive without META-INF so the APK really has no signature.
rm -rf "$WORK/unpacked" "$WORK/artifacts/app-unsigned.apk"
mkdir -p "$WORK/unpacked"
unzip -q "$APK" -d "$WORK/unpacked"
rm -rf "$WORK/unpacked/META-INF"
( cd "$WORK/unpacked" && zip -q -r "$WORK/artifacts/app-unsigned.apk" . )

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
unsigned_apk = "sign"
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
apk = [a for app in d["apps"] for a in app["apks"] if app["appid"] == sys.argv[2]]
assert apk, d
assert apk[0]["signed"] is False, apk
PY

echo "== check"
"$BIN" check --config "$WORK/fdroid-repo.toml" --all

echo "== release"
"$BIN" release --config "$WORK/fdroid-repo.toml" --all --yes

echo "== verify"
"$BIN" verify --config "$WORK/fdroid-repo.toml"

echo "== index assertions"
python3 - "$WORK" "$APPID" "$VC" <<'PY'
import hashlib, json, os, re, subprocess, sys
work, appid, vc = sys.argv[1], sys.argv[2], int(sys.argv[3])
idx = json.load(open(os.path.join(work, "repo", "index-v2.json")))
pkg = idx["packages"][appid]
matches = [v for v in pkg["versions"].values()
           if v.get("manifest", {}).get("versionCode") == vc]
assert len(matches) == 1, (vc, pkg["versions"].keys())
ver = matches[0]
name = ver["file"]["name"].lstrip("/")
path = os.path.join(work, "repo", name)
data = open(path, "rb").read()
assert hashlib.sha256(data).hexdigest() == ver["file"]["sha256"]
assert len(data) == ver["file"]["size"]
res = subprocess.run(["apksigner", "verify", "--print-certs", path],
                     capture_output=True, text=True)
assert res.returncode == 0, (res.stdout, res.stderr)
m = re.search(r"certificate SHA-256 digest:\s*([0-9a-fA-F:]+)", res.stdout)
assert m, res.stdout
fp = re.sub(r"[^0-9a-f]", "", m.group(1).lower())
assert ver["manifest"]["signer"]["sha256"] == [fp], (fp, ver["manifest"]["signer"])
assert pkg["metadata"]["preferredSigner"] == fp, pkg["metadata"]
assert not os.path.exists(os.path.join(work, "unsigned", name)), "unsigned copy left behind"
print("index-v2.json OK:", name, len(data), "bytes, signer", fp[:16])
PY

echo "PASS"
