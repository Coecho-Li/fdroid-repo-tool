# fdroid-repo-client

`fdroid-repo-client` is the standalone Linux command-line client for
`fdroid-repo-tool --web`. It talks directly to [`/api/v1`](api-v1.md). It does
not depend on FTXUI, a browser, `curl`, or the server's Python runtime, and
connects over ordinary TCP (`http://`, with an optional reverse-proxy path
prefix) or a Unix socket. Authentication is left to the deployment boundary;
the client stores no credentials itself.

**Responsibility boundary**: the client only calls `/api/v1` (upload, preview,
confirm, publish, inspect jobs) and renders what the server returns. The
client renders its own output in its `--lang` / config `language` and appends
`lang=<code>` (for example `zh-CN`, `en-US`, or any installed PO language) to API requests so server-side issue messages and
suggestions use the same language; the daemon server does not depend on its
own locale.
Repository paths, check policy, `fdroid update` switches (`[update]`, e.g.
`--rename-apks`, `--clean`, `--icons`), `auto_icon`/`refresh_icon`, web listen
address and signing keys are server-side settings; the client never reads,
configures or sends them. Publishing is a full repository update and
post-publish verification is performed by the server for the whole repository.

## Installation and connection

The client is provided by a separate `fdroid-repo-client` deb package
(`/usr/bin/fdroid-repo-client`), so it can be installed without the server.
It adds no runtime library dependencies beyond the C++ runtime (the TOML
parser is linked header-only). Desktop notifications use the optional
`notify-send` (`libnotify-bin` on Debian/Ubuntu) and are skipped silently when
it is not installed.

The server address is resolved in this order:

1. `--server <url>` (`-s`)
2. `FDROID_REPO_SERVER` environment variable (with `FRT_SERVER` as fallback)
3. `server` in the client config file
4. default `http://127.0.0.1:8080`

Supported forms are `http://host[:port][/prefix]`, IPv6
`http://[::1]:8080`, and `unix:/run/fdroid-repo-tool/web.sock`. Direct
`https://` connections are not supported; use a local reverse proxy or a Unix
socket when TLS is needed.

The client config file defaults to
`${XDG_CONFIG_HOME:-~/.config}/fdroid-repo-tool/client.toml` (overridable with
`--config` / `-c` or `FDROID_REPO_CLIENT_CONFIG`); all fields are optional. A
missing default file uses built-in defaults; a missing explicitly requested
path or environment-variable path is a configuration error. The deb ships an
example at
`/usr/share/doc/fdroid-repo-client/examples/client.toml`:

```bash
mkdir -p ~/.config/fdroid-repo-tool
cp /usr/share/doc/fdroid-repo-client/examples/client.toml ~/.config/fdroid-repo-tool/client.toml
```

Example contents:

```toml
[client]
server = "http://127.0.0.1:8080"
language = "auto"         # output language: auto / en-US / zh-CN / any installed PO tag
notify = true             # enable desktop notifications
show_unchanged = false    # show unchanged entries in the preview tree
```

`server` and `language` may also be placed at the top level (without a
`[client]` section). Output language follows `LANGUAGE`/`LC_ALL`/`LANG` (a
Chinese locale switches to Chinese), and can be overridden with
`--lang <code>|auto` or the config file's `language` (available languages are discovered from the installed `po/*.po` catalogs). Help, prompts,
errors, and tables stay consistent.

## Shell completion

The deb installs bash, zsh, and fish completion files; reopen the shell after
installation:

```text
/usr/share/bash-completion/completions/fdroid-repo-client
/usr/share/zsh/vendor-completions/_fdroid-repo-client
/usr/share/fish/vendor_completions.d/fdroid-repo-client.fish
```

The server package ships the `fdroid-repo-tool` completion files as well.
Completions cover global options, commands, subcommands, `help <command>`,
`--config` file paths, `--lang` values, and file paths for upload, publish, and
metadata upload.

## Global options

```text
-s, --server <url>     server address (http:// or unix:)
-c, --config <path>    client config file
    --lang <code>      output language: auto or an installed PO language (e.g. zh-CN, en-US)
    --json             emit one JSON document on stdout (errors as JSON on stderr)
    --no-notify        disable desktop notifications
-q, --quiet            suppress upload/job progress and streamed logs
    --non-interactive  script mode (alias --script): implies --json, never reads
                       stdin or prompts; all confirmations must be explicit and
                       failures exit non-zero immediately
    --show-unchanged   show unchanged entries in the preview tree
-V, --version          show version
-h, --help             show help; also `fdroid-repo-client help <command>`
```

## Common commands

```bash
# Service, repositories and apps
fdroid-repo-client info
fdroid-repo-client repos
fdroid-repo-client apps
fdroid-repo-client app [appid]

# Upload and wait for background APK scanning
fdroid-repo-client upload <file.apk>...
fdroid-repo-client uploads
fdroid-repo-client upload-show [upload-id]

# Preview and publish
fdroid-repo-client preview [upload-id] [--app <appid> | --appids a,b]
fdroid-repo-client preview --app <appid> [--version-code N]
fdroid-repo-client preview show [preview-id]
fdroid-repo-client publish [--ack] [--typed <text>] [--yes] [--dry-run] <file.apk>...
fdroid-repo-client publish --upload <upload-id> [options]
fdroid-repo-client publish --preview <preview-id> [options]
fdroid-repo-client publish --app <appid> [options]

# Jobs
fdroid-repo-client job [job-id] [--follow]

# Metadata
fdroid-repo-client metadata show [appid]
fdroid-repo-client metadata edit <appid> [--name V] [--summary V] [--description V]
    [--license V] [--categories a,b] [--source-code URL] [--issue-tracker URL]
    [--website URL] [--author-name V] [--version-code N] [--version-name V]
fdroid-repo-client metadata upload <appid> <file.yml>
```

### Interactive mode

The default mode is interactive with human-readable output. Running
`fdroid-repo-client` without a command opens an interactive menu; IDs or
arguments may also be omitted from individual commands, in which case the
client fetches candidates from the server and shows an **inline selection
list** (not a full-screen TUI): move with `↑/↓`, confirm with `Enter`, type to
filter live, and press `Space` to mark items in multi-select lists; typing a
number and pressing Enter still works as a fallback. This avoids looking up and
copying `upload_id`, `preview_id`, `job_id`, or `appid` by hand:

- `app`, `upload-show`, `preview`, `publish`, `job`, `metadata show|edit|upload`:
  choose an app/upload/preview/job when the target is omitted.
- `upload`, `publish <files>`: prompts for space-separated paths when files are
  omitted.
- `publish` with none of `--upload`/`--preview`/`--app`/files first asks for
  the publish mode.
- `preview <upload-id>`, `publish --upload <id>`: when the upload contains
  multiple APKs and no `--app`/`--appids` was given, a multi-select list asks
  which apps to preview/publish.
- `metadata edit` without fields prompts field by field with current values
  and only submits changed fields.

For scripts/CI use `--non-interactive` (alias `--script`): it implies `--json`,
disables all progress and prompts, emits machine-readable JSON, and exits
non-zero immediately on any error. `--json` alone can also be used in
interactive runs to emit only JSON on stdout (prompts stay on stderr).

### Publish confirmation

`publish` works in this order:

- A blocked preview (`blocked=true`) exits with code 1 without publishing;
  `--dry-run` only creates and shows the preview (the preview object in JSON
  mode) and returns 0.
- When warnings need acknowledgement (`needs_ack=true`), an interactive
  terminal prompts; non-interactive runs require `--ack`, otherwise exit 2
  (`ack_required`).
- For same-version replacement (`replace=true`, which is blocked when the
  server has `allow_replace=false`), an interactive terminal asks for the
  preview's `confirm_text` (the repository name); non-interactive runs require
  `--typed <repo-name>`, otherwise exit 2 (`confirmation_required`).
- Finally a publish confirmation is required; interactive terminals ask, and
  non-interactive runs require `--yes`. `--ack`/`--typed` are never implied by
  `--yes`, preventing accidental scripted publishes.
- Rejected confirmations do not consume the server preview.

Scripted publish example:

```bash
fdroid-repo-client --non-interactive publish --upload <upload-id> \
  --ack --typed spark --yes
```

`metadata edit` first `GET`s existing metadata and only submits fields passed
on the command line; untouched `Builds`, `Binaries`, `AllowedAPKSigningKeys`,
etc. are preserved. `metadata upload` uploads a single YAML file; the server
validates that the top level is a mapping before atomic replacement, and
invalid YAML returns `invalid_metadata` without touching the original file.

### Notifications and job logs

`upload` and `publish` poll the async job and stream its log in the terminal
(`--quiet` or `--json` disables progress and streamed logs). `publish`
completion/failure and successful `metadata edit|upload` call
`notify-send -a fdroid-repo-client`; disable with `--no-notify` or
`notify = false` in the config.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | success |
| 1 | preview is blocked |
| 2 | confirmation required or canceled (`--ack`/`--typed`/`--yes` missing or interactive refusal) |
| 3 | configuration error (config file, server address, language) |
| 4 | usage error |
| 5 | API request or background job failure |
| 6 | network or protocol error |

## JSON mode

With `--json`, successful results print one JSON object on stdout (the raw
server response or a summary containing `upload`/`job`, `preview_id`/`job`,
etc.); errors print the standard error envelope on stderr:

```json
{"error":{"code":"ack_required","message":"...","status":422}}
```

`status` is present only when the error corresponds to an HTTP response.
`--non-interactive` implies `--json`.
