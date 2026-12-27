#!/usr/bin/env bash
# Smoke-test the bash completion scripts without needing a real shell session.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
CLIENT="$ROOT/completions/bash/fdroid-repo-client"
SERVER="$ROOT/completions/bash/fdroid-repo-tool"

for f in "$CLIENT" "$SERVER" \
         "$ROOT/completions/zsh/_fdroid-repo-client" "$ROOT/completions/zsh/_fdroid-repo-tool" \
         "$ROOT/completions/fish/fdroid-repo-client.fish" "$ROOT/completions/fish/fdroid-repo-tool.fish"; do
  [ -s "$f" ] || { echo "missing completion file: $f" >&2; exit 1; }
done

bash -n "$CLIENT"
bash -n "$SERVER"

check_client() {
  local words=("$@")
  COMP_WORDS=("${words[@]}")
  COMP_CWORD=$(( ${#COMP_WORDS[@]} - 1 ))
  COMPREPLY=()
  _fdroid_repo_client
  printf '%s\n' "${COMPREPLY[@]}"
}

has() {
  local needle=$1
  shift
  if [ "$#" -gt 0 ]; then
    printf '%s\n' "$@" | grep -Fxq -- "$needle"
  else
    grep -Fxq -- "$needle"
  fi
}

# shellcheck disable=SC1090
source "$CLIENT"
out=$(check_client fdroid-repo-client "")
has upload <<< "$out" || { echo "top-level commands missing upload: $out" >&2; exit 1; }
has menu <<< "$out" || { echo "top-level commands missing menu: $out" >&2; exit 1; }

out=$(check_client fdroid-repo-client metadata "")
has edit <<< "$out" || { echo "metadata subcommands missing edit: $out" >&2; exit 1; }

out=$(check_client fdroid-repo-client metadata edit "--")
has --categories <<< "$out" || { echo "metadata edit options missing --categories: $out" >&2; exit 1; }

out=$(check_client fdroid-repo-client publish "--")
has --typed <<< "$out" || { echo "publish options missing --typed: $out" >&2; exit 1; }

out=$(check_client fdroid-repo-client --lang "")
has zh-CN <<< "$out" || { echo "--lang values missing zh-CN: $out" >&2; exit 1; }

out=$(check_client fdroid-repo-client help "")
has publish <<< "$out" || { echo "help completion missing publish: $out" >&2; exit 1; }

# shellcheck disable=SC1090
source "$SERVER"
COMP_WORDS=(fdroid-repo-tool --)
COMP_CWORD=1
COMPREPLY=()
_fdroid_repo_tool
has --config "${COMPREPLY[@]}" || { echo "server options missing --config" >&2; exit 1; }

COMP_WORDS=(fdroid-repo-tool --lang "")
COMP_CWORD=2
COMPREPLY=()
_fdroid_repo_tool
has zh-CN "${COMPREPLY[@]}" || { echo "server --lang values missing zh-CN" >&2; exit 1; }

echo "completion smoke passed"
