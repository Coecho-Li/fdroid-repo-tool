# fdroid-repo-tool HTTP API v1

中文版：[`api-v1.zh-CN.md`](api-v1.zh-CN.md)

`/api/v1/*` is a versioned JSON API served by the same optional `--web`
process as the browser UI. It shares the configured repository, artifact
snapshot, upload store, preview cache, asynchronous job manager and publish
pipeline (`build_release_inputs()` / `publish_selected()`) with the HTML UI
and the CLI/TUI.

Future v1 changes will be additive and backwards compatible. Existing HTML
routes keep their previous behaviour.

## Deployment and authentication

The process has **no built-in authentication**, matching the browser UI. It
is designed to run behind the same deployment boundary as the rest of
`--web`:

- loopback TCP (`[web].listen = "127.0.0.1:8080"`), optionally behind a
  reverse proxy that authenticates clients;
- a Unix socket (`--listen unix:/path/to/web.sock`) with filesystem
  permissions;
- or another trusted local transport.

Do not expose the listening address directly to untrusted networks.

### systemd and socket activation

The server supports systemd socket activation: when `LISTEN_PID` names the
process and `LISTEN_FDS=1`, it adopts the inherited listening stream socket on
fd 3 instead of binding a new address, and it never unlinks a systemd-owned
socket path. It also speaks the minimal `NOTIFY_SOCKET` protocol, sending
`READY=1` after startup and `STOPPING=1` before exit, so `Type=notify` works.

Example units are shipped in `contrib/systemd/` (installed to
`/usr/share/doc/fdroid-repo-tool/examples/systemd/`):

```ini
# fdroid-repo-tool.socket
[Socket]
ListenStream=/run/fdroid-repo-tool/web.sock
SocketUser=fdroid
SocketGroup=fdroid
SocketMode=0660
DirectoryMode=0755
RemoveOnStop=true

[Install]
WantedBy=sockets.target
```

```ini
# fdroid-repo-tool.service
[Unit]
Requires=fdroid-repo-tool.socket
After=network.target fdroid-repo-tool.socket

[Service]
Type=notify
NotifyAccess=main
User=fdroid
Group=fdroid
ExecStart=/usr/bin/fdroid-repo-tool web --config /etc/fdroid-repo-tool/config.toml
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Configure the client with `server = "unix:/run/fdroid-repo-tool/web.sock"`;
client users must be in the `fdroid` group (or use the same user as the
service). Without socket activation you can instead pass
`--listen unix:/run/fdroid-repo-tool/web.sock` to the service, in which case
the program creates and cleans up the socket itself.

## Configuration

`[web]` in `fdroid-repo.toml`:

```toml
[web]
listen = "127.0.0.1:8080"   # or "unix:/run/fdroid-repo-tool/web.sock"
max_upload_mb = 256          # total request body limit for multipart uploads
max_upload_files = 64        # maximum number of files in one upload
```

`--listen` on the command line overrides `[web].listen`. The default bind
address is `127.0.0.1:8080`.

`[policy]`, `[paths]`, `[update]` (`fdroid update` switches such as
`rename_apks`, `use_date_from_apk`, `pretty`, `clean`, `resize_icons`,
`allow_disabled_algorithms`, `delete_unknown`) and repository/key settings are
**server-side** configuration, managed through the server config file or Web
Settings. API clients never read or override these settings; `commands` in a
preview is only the server-generated plan for its current configuration, and a
client must not construct `fdroid update` arguments itself.

Publishing uses **full repository update** semantics: `fdroid update` rebuilds
the whole repository index, and the selected APKs are only added first.
Post-publish verification checks every version and icon in the index, not only
the selected APKs.

## Conventions

- Response bodies are UTF-8 JSON with
  `Content-Type: application/json; charset=utf-8`.
- **Per-request language**: a daemon server does not depend on its process
  locale; the requester decides. Resolution order: `?lang=<code>` (for example `zh-CN`, `en-US`, or any installed
  `po/*.po` language; sent by the client), browser cookie `frt_lang`, `Accept-Language` header, then
  the server `[ui] language` fallback (`auto` falls back to English). Issue
  messages and `suggestion` fields are localized per request and never leak
  language state between requests.
- Timestamps are ISO-8601 UTC strings, for example `2026-12-26T12:00:00Z`.
- File sizes are integers in bytes.
- Enum values are lowercase (`scanning`, `ready`, `failed`, `published`,
  `running`, `done`, `blocked`, `warn`, `ok`, `added`, `modified`,
  `unchanged`, `deleted`, `new`, `upgrade`, `downgrade`, `same`).
- A preview is identified by `preview_id`, an upload by `upload_id` and an
  asynchronous task by `job_id`.
- JSON request bodies use `Content-Type: application/json` and must be JSON
  objects no larger than 1 MiB (`413 request_too_large`). Requests that accept
  an optional body may omit both the body and `Content-Type`.
- Asynchronous actions return `202 Accepted` with a `job_id` and a `Location`
  header pointing at the job. Poll `GET /api/v1/jobs/{id}` until `state` is
  `done` or `failed`.
- Uploads use `multipart/form-data` with one or more `files` fields.

### Errors

Every API error uses one envelope:

```json
{
  "error": {
    "code": "confirmation_required",
    "message": "same-version replacement requires typing the repository name",
    "details": {"required": "spark"}
  }
}
```

`code` is a stable English identifier; `message` is human-readable. `details`
is omitted when empty. Status codes:

| HTTP | Meaning | Typical codes |
|---|---|---|
| 400 | invalid input, malformed JSON, bad metadata | `invalid_argument`, `invalid_json`, `invalid_request`, `no_files`, `too_many_files`, `invalid_metadata` |
| 404 | missing/expired resource or unknown route | `not_found`, `app_not_found`, `upload_not_found`, `preview_not_found`, `job_not_found`, `version_not_found` |
| 405 | unsupported method for the route | `method_not_allowed` (with `Allow` header) |
| 409 | operation blocked or conflicting | `preview_blocked`, `publish_in_progress`, `upload_not_ready`, `repo_state_invalid` |
| 413 | request or metadata too large | `request_too_large`, `metadata_too_large`, `upload_too_large` |
| 415 | wrong request media type | `unsupported_media_type` |
| 422 | confirmation missing, or nothing usable to preview/publish | `ack_required`, `confirmation_required`, `no_apks_selected`, `upload_failed` |
| 500 | internal failure | `internal_error`, `metadata_save_failed`, `upload_store_failed` |

405 responses include an `Allow` header (for example `Allow: GET, POST`).
202 responses include a `Location` header pointing at the job.

## Endpoints

### Service info

`GET /api/v1/info` (also `GET /api/v1`)

```json
{
  "name": "fdroid-repo-tool",
  "version": "0.3.0",
  "api_version": 1,
  "features": ["publish", "upload", "metadata", "preview"],
  "limits": {
    "max_upload_bytes": 268435456,
    "max_json_bytes": 1048576,
    "max_files": 64
  },
  "repo": {
    "name": "spark",
    "base": "/home/user/projects/spark-fdroid",
    "artifacts": "/home/user/downloads/artifacts"
  }
}
```

`GET /api/v1/health` returns `{"ok":true}` and is a convenient liveness check.

### Repositories

`GET /api/v1/repos` lists configured repositories and their index state:

```json
{
  "active": "spark",
  "repos": [
    {
      "name": "spark",
      "base": "/home/user/projects/spark-fdroid",
      "default": true,
      "active": true,
      "index_ok": true,
      "exists": true,
      "published_apps": 3,
      "error": ""
    }
  ]
}
```

### Apps

`GET /api/v1/apps[?rescan=1]` lists apps scanned from the configured artifacts
directory. `rescan=1` performs a synchronous rescan before listing.

```json
{
  "repo": "spark",
  "apps": [
    {
      "appid": "org.example.app",
      "name": "Example",
      "version_code": 42,
      "version_name": "1.2.3",
      "status": "new",
      "has_metadata": true,
      "metadata_ok": true,
      "apk_ok": true,
      "apk_path": "/artifacts/example-signed.apk",
      "apk_filename": "example-signed.apk",
      "apk_size": 1234567,
      "sha256": "...",
      "signer": "...",
      "unsigned": false,
      "error": "",
      "apk_count": 1,
      "published": false,
      "latest_published_version_code": 0
    }
  ]
}
```

`POST /api/v1/rescan` starts a background scan and returns
`202 {"job_id":"..."}` with `Location: /api/v1/jobs/{id}`.

`GET /api/v1/apps/{appid}` returns details for one app: `appid`, `name`,
`has_metadata`, `metadata_ok`, `metadata_error`, the full `metadata` object
(see below), `status`, scanned `apks` (same fields as an APK in a preview),
published `versions` (`version_code`, `version_name`, `file_name`, `sha256`,
`size`, `signer`, `added`) and `latest_published_version_code`. Unknown app →
`404 app_not_found`; malformed id → `400 invalid_argument`.

### Metadata

`GET /api/v1/apps/{appid}/metadata` returns the parsed
`metadata/<appid>.yml`:

```json
{
  "appid": "org.example.app",
  "exists": true,
  "ok": true,
  "error": "",
  "name": "Example",
  "summary": "Short summary",
  "description": "Long description",
  "license": "MIT",
  "categories": ["Testing"],
  "source_code": "https://example.org/src",
  "issue_tracker": "",
  "website": "",
  "author_name": "",
  "current_version_code": 42,
  "builds": [
    {
      "version_code": 42,
      "version_name": "1.2.3",
      "disable": false,
      "binary": true,
      "commit": ""
    }
  ],
  "allowed_keys": []
}
```

`PUT /api/v1/apps/{appid}/metadata`

Edits metadata fields with a JSON body. Only the fields present are changed;
all other YAML content (`Builds`, `Binaries`, `AllowedAPKSigningKeys`,
unknown keys) is preserved by rewriting the whole document with PyYAML
(YAML comments and key ordering are not preserved). Setting a field to `null`
or `""` clears it.

Accepted fields: `name`, `summary`, `description`, `license`, `categories`
(array of strings, comma/newline separated string, or `null` to clear),
`source_code`, `issue_tracker`, `website`, `author_name`, `version_code`
(non-negative integer), `version_name`. For a new app without `version_code`
in the body, the newest scanned APK's `versionCode` and (unless supplied)
`versionName` are used to create the `Builds` entry. When `version_name` is
given without `version_code` for existing metadata, it updates the current
build (or newest `Builds` entry).

Response: the updated metadata object (same shape as `GET`). Invalid types →
`400 invalid_argument`; save failure → `500 metadata_save_failed`. Unknown app →
`404 app_not_found`.

`POST /api/v1/apps/{appid}/metadata`

Uploads a raw YAML file with `Content-Type: multipart/form-data`. Use a single
part named `file` or `files`. Limits: one file, at most 1 MiB
(`413 metadata_too_large`). The server validates that the top level is a YAML
mapping before atomically replacing `metadata/<appid>.yml` (preserving the
uploaded content exactly). Invalid YAML or non-mapping → `400 invalid_metadata`
(original file untouched); missing file part → `400 no_files`; more than one →
`400 invalid_argument`. Response: the parsed metadata object.

### Uploads

`POST /api/v1/uploads`

`multipart/form-data` with one or more parts named `files`. The request body
is limited by `limits.max_upload_bytes` (`413 upload_too_large` when exceeded)
and the number of files by `limits.max_files` (`400 too_many_files`). Files
are stored under `<cache>/web-uploads/<upload_id>/` and scanned in the
background with androguard.

Immediately accepted response (`202`):

```json
{"upload_id": "up-1", "job_id": "job-1", "status": "scanning"}
```

`Location: /api/v1/jobs/job-1`.

`GET /api/v1/uploads` lists uploads newest first:

```json
{"uploads": [{"id": "up-1", "created_at": "...", "status": "scanning", "error": "", "bytes": 12345, "files": 1, "apks": 0}]}
```

`GET /api/v1/uploads/{id}` returns the summary (`id`, `created_at`,
`status`, `error`, `bytes`, `files` count) plus the parsed file list and
usable APKs. Note that `files` and `apks` are arrays in this response (the
`files` integer count from the summary is replaced by the array):

```json
{
  "id": "up-1",
  "created_at": "...",
  "status": "ready",
  "error": "",
  "bytes": 12345,
  "files": [
    {"name": "example-signed.apk", "size": 12345, "appid": "org.example.app",
     "version_code": 42, "version_name": "1.2.3", "error": ""}
  ],
  "apks": [
    {"appid": "org.example.app", "package": "org.example.app", "path": "...",
     "filename": "0-example-signed.apk", "version_code": 42,
     "version_name": "1.2.3", "label": "Example", "min_sdk": 23,
     "target_sdk": 35, "debuggable": false, "test_only": false, "abis": ["arm64-v8a"],
     "signer": "...", "signers": ["..."], "signature_ok": true,
     "v1_signed": true, "v2_signed": true, "v3_signed": false, "unsigned": false,
     "size": 12345, "sha256": "...", "error": "", "ok": true}
  ]
}
```

Status values: `scanning`, `ready`, `failed` (no usable APK; `error` explains
why), `published` (published via a preview).

### Previews

A preview captures the snapshot of inputs (metadata, repository state, APKs),
checks, preflight, index diff and publish plan at that moment. It expires one
hour after creation and is consumed by a successful publish start.

APK objects (in `apks` arrays) and issue objects are shared across endpoints:

```json
{"severity": "warn", "code": "file_name", "message": "...", "detail": "", "file": "...", "suggestion": ""}
```

`suggestion` contains a localized actionable remediation for blocking
(`severity == "block"`) issues and is an empty string otherwise.

Creating previews:

- `POST /api/v1/apps/{appid}/previews` — body `{}` or
  `{"version_code": N}` selects the newest scanned APK or a specific version
  from the artifact directory. Errors: `404 app_not_found`,
  `404 version_not_found`.
- `POST /api/v1/uploads/{upload_id}/previews` — body `{}` or
  `{"appid": "org.example.app"}` / `{"appids": ["a", "b"]}`. An empty body
  previews all usable APKs in the upload. Errors: `404 upload_not_found`,
  `409 upload_not_ready` (still scanning), `422 upload_failed`,
  `404 app_not_found` when none of the requested appids are in the upload,
  `422 no_apks_selected`.
- `POST /api/v1/previews` — body with exactly one of `upload_id` (plus optional
  `appid`/`appids`), `appid` (string) or `appids` (array) referencing apps in
  the artifact directory. Body may be empty only for errors; missing
  `upload_id`/`appid`/`appids` → `400 invalid_argument`.

All return `201 Created`, `Location: /api/v1/previews/{preview_id}`, with:

```json
{
  "id": "pv-1",
  "upload_id": "up-1",
  "appid": "org.example.app",
  "created_at": "2026-12-26T12:00:00Z",
  "expires_at": "2026-12-26T13:00:00Z",
  "blocked": false,
  "needs_ack": false,
  "replace": false,
  "allow_replace": false,
  "confirm_text": "spark",
  "plan_ok": true,
  "plan_error": "",
  "warnings": ["APK filename is not canonical"],
  "issues": [],
  "preflight": [],
  "checks": {"blocks": 0, "warns": 1, "oks": 5},
  "diff": {
    "added": 1, "modified": 0, "unchanged": 0,
    "tree": [{"kind": "repo", "name": "spark", "meta": "", "change": "modified", "children": []}]
  },
  "apks": [],
  "commands": [{"display": "fdroid update", "argv": ["fdroid", "update"], "destructive": false}],
  "copies": [{"src": "...", "dst": "...", "appid": "org.example.app", "version_code": 42}],
  "create_metadata": [],
  "removals": [],
  "icons": [{"appid": "org.example.app", "src": "...", "dst": "..."}],
  "signs_unsigned": false,
  "unsigned_count": 0,
  "full_repo_update": true
}
```

- `blocked` is true when any check or preflight issue is a block, the publish
  plan is not ok, or same-version replacement is needed while
  `allow_replace=false`.
- `needs_ack` is true when there are warnings that need acknowledgement.
- `replace` is true when the plan replaces an existing version; the publish
  confirmation must type `confirm_text` (the repository name) as `typed`.
- `warnings` de-duplicates warning messages.
- `removals` lists redundant repository APK paths (old files byte-identical to a selected APK) that are removed before publishing and restored from backup on failure. When an identical APK already exists in the repository (for example an old `<appid>_<versionCode>_<signer>.apk`), it is not copied again and has no entry in `copies`.
- `full_repo_update` is always `true`: `fdroid update` rebuilds the whole
  repository index; `diff` shows the changes added by this publish and the
  post-publish `verify` checks the entire repository.

`GET /api/v1/previews` lists live preview summaries
(`id`, `upload_id`, `appid`, `created_at`, `expires_at`, `blocked`,
`needs_ack`, `replace`) newest first. Expired previews are cleaned up.
`GET /api/v1/previews/{id}` returns the full preview object; unknown or expired
→ `404 preview_not_found`.

`POST /api/v1/previews/{id}/publish`

Body `{ "ack": true|false, "typed": "spark" }` (both optional; default
`ack=false`, `typed=""`). Validation order:

1. Unknown/expired preview → `404 preview_not_found`.
2. Blocked → `409 preview_blocked` with `details.preview_id`.
3. `needs_ack` and `!ack` → `422 ack_required`.
4. `replace` and `typed != confirm_text` → `422 confirmation_required` with
   `details.required` equal to the repository name.
5. Another publish job already running → `409 publish_in_progress`.

Failures 2–5 do **not** consume the preview. On success the preview is
removed and a publish job starts:

```json
{"job_id": "job-2", "upload_id": "up-1", "preview_id": "pv-1"}
```

`202 Accepted`, `Location: /api/v1/jobs/job-2`. Only one publish job may run at
a time; the job executes the same eager-checked snapshot publish with backup,
rollback, full-repository `fdroid update` and post-publish verification of the
whole index as the CLI/TUI/HTML flows. When it succeeds, the associated upload
(if any) becomes `published`.

### Jobs

`GET /api/v1/jobs` lists jobs newest first:

```json
{"jobs": [{"id": "job-2", "kind": "publish", "state": "running", "progress": 0,
           "error": "", "created_at": "...", "appid": "org.example.app",
           "upload_id": "up-1", "result": {"url": "/api/v1/uploads/up-1", "upload_id": "up-1"}}]}
```

`kind` is `publish`, `upload`, `rescan` (and `metadata` is reserved). `state`
is `running`, `done` or `failed`. `result` is `null` when the job has no result
URL. Up to 100 jobs are kept; finished older jobs are pruned.

`GET /api/v1/jobs/{id}` returns the summary plus:

- `log`: job output. The tail is limited to 64 KiB; when truncated, `log`
  starts with `…\n` and is cut on a UTF-8 character boundary.
- `log_bytes`: total bytes currently retained in the job log (up to the
  internal 2 MiB cap) before tail truncation.
- `log_truncated`: whether the 64 KiB tail was applied.
- `rolled_back`: whether a failed publish restored the previous repository.
- `ok`: whether the job completed successfully.
- `verify`: array of post-publish verification issues.

Unknown id → `404 job_not_found`.
