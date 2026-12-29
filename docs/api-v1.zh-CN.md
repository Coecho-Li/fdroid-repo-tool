# fdroid-repo-tool HTTP API v1（中文）

`/api/v1/*` 是由可选 `--web` 进程提供的版本化 JSON API，与浏览器 UI 共用同一套
仓库配置、APK 扫描快照、上传存储、预览缓存、异步任务管理器和发布流程
（`build_release_inputs()` / `publish_selected()`）。

v1 之后只做向后兼容的增量变更。已有 HTML 路由保持原有行为。

## 部署与认证

进程**没有内置认证**，与浏览器 UI 一致，应运行在受控的部署边界内：

- 环回 TCP（`[web].listen = "127.0.0.1:8080"`），可由反向代理负责认证；
- Unix socket（`--listen unix:/path/to/web.sock`），通过文件权限控制访问；
- 或其他可信的本机传输方式。

不要把监听地址直接暴露给不可信网络。

### systemd 与 socket activation

支持 systemd socket activation：如果 systemd 设置了 `LISTEN_PID`（等于当前进程）
和 `LISTEN_FDS=1`，服务端会直接接管继承的 fd 3（监听流式 socket），不会重新
bind，也不会删除 systemd 拥有的 socket 文件。服务端同时支持 `NOTIFY_SOCKET`，
启动完成后发送 `READY=1`，退出前发送 `STOPPING=1`，可配合 `Type=notify` 使用。

示例单元文件见仓库 `contrib/systemd/`（安装后在
`/usr/share/doc/fdroid-repo-tool/examples/systemd/`）：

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

客户端配置 `server = "unix:/run/fdroid-repo-tool/web.sock"`；客户端用户需属于
`fdroid` 组（或使用与服务端相同的用户）。如果不使用 `.socket` 激活，也可以直接
在 service 的 `ExecStart` 中加 `--listen unix:/run/fdroid-repo-tool/web.sock`，
由程序自行创建和清理 socket。

## 配置

`fdroid-repo.toml` 中的 `[web]`：

```toml
[web]
listen = "127.0.0.1:8080"   # 或 "unix:/run/fdroid-repo-tool/web.sock"
max_upload_mb = 256          # multipart 上传的请求体总大小上限
max_upload_files = 64        # 单次上传的文件数量上限
```

命令行 `--listen` 会覆盖 `[web].listen`。默认监听 `127.0.0.1:8080`。

`[policy]`、`[paths]`、`[update]`（`fdroid update` 参数开关，如 `rename_apks`、
`use_date_from_apk`、`pretty`、`clean`、`resize_icons`、
`allow_disabled_algorithms`、`delete_unknown`）以及仓库/密钥配置都属于**服务端**
设置，由服务端配置文件或 Web Settings 管理。API 客户端不读取、不覆盖这些设置；
预览响应中的 `commands` 只是服务端按当前配置生成的计划，客户端必须原样展示或交给
服务端执行，不能自行拼接 `fdroid update` 参数。

发布语义是**完整仓库更新**：`fdroid update` 会重建整个仓库索引，所选 APK 只是先
加入仓库。发布后校验会检查索引中的全部版本和图标，而不是只检查本次所选 APK。

## 通用约定

- 响应体为 UTF-8 JSON，`Content-Type: application/json; charset=utf-8`。
- **请求级语言**：服务端作为 daemon 运行时语言由请求者决定，不读取或依赖进程
  locale。解析顺序：`?lang=<code>`（例如 `zh-CN`、`en-US` 或任一已安装的 `po/*.po` 语言；客户端默认发送）→ 浏览器 cookie
  `frt_lang` → `Accept-Language` 头 → 服务端 `[ui] language` 回退（`auto` 回退
  英文）。API 的 issue 消息与 `suggestion` 字段按本次请求语言本地化，不同请求之间
  互不影响。
- 时间戳为 ISO-8601 UTC 字符串，例如 `2026-12-26T12:00:00Z`。
- 文件大小为整数，单位为字节。
- 枚举值使用小写（`scanning`、`ready`、`failed`、`published`、`running`、`done`、
  `blocked`、`warn`、`ok`、`added`、`modified`、`unchanged`、`deleted`、`new`、
  `upgrade`、`downgrade`、`same`）。
- 预览用 `preview_id`、上传用 `upload_id`、异步任务用 `job_id` 标识。
- JSON 请求体使用 `Content-Type: application/json`，必须是 JSON 对象且不超过
  1 MiB（`413 request_too_large`）。允许空 body 的请求可以省略 body 和
  `Content-Type`。
- 异步操作返回 `202 Accepted`、`job_id` 和指向任务的 `Location` 头。轮询
  `GET /api/v1/jobs/{id}` 直到 `state` 为 `done` 或 `failed`。
- 上传使用 `multipart/form-data`，文件字段名为 `files`。

### 错误格式

所有 API 错误使用统一信封：

```json
{
  "error": {
    "code": "confirmation_required",
    "message": "same-version replacement requires typing the repository name",
    "details": {"required": "spark"}
  }
}
```

`code` 是稳定的英文标识；`message` 为人类可读信息；`details` 为空时省略。状态码：

| HTTP | 含义 | 常见 code |
|---|---|---|
| 400 | 非法输入、JSON 错误、metadata 非法 | `invalid_argument`, `invalid_json`, `invalid_request`, `no_files`, `too_many_files`, `invalid_metadata` |
| 404 | 资源不存在/过期或路由未知 | `not_found`, `app_not_found`, `upload_not_found`, `preview_not_found`, `job_not_found`, `version_not_found` |
| 405 | 方法不支持 | `method_not_allowed`（带 `Allow` 头） |
| 409 | 操作被阻止或冲突 | `preview_blocked`, `publish_in_progress`, `upload_not_ready`, `repo_state_invalid` |
| 413 | 请求或 metadata 过大 | `request_too_large`, `metadata_too_large`, `upload_too_large` |
| 415 | 媒体类型错误 | `unsupported_media_type` |
| 422 | 缺少确认或没有可预览/发布的内容 | `ack_required`, `confirmation_required`, `no_apks_selected`, `upload_failed` |
| 500 | 内部失败 | `internal_error`, `metadata_save_failed`, `upload_store_failed` |

405 响应带 `Allow` 头（例如 `Allow: GET, POST`）；202 响应带 `Location` 头。

## 端点

### 服务信息

`GET /api/v1/info`（`GET /api/v1` 也可）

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

`GET /api/v1/health` 返回 `{"ok":true}`，适合做存活检查。

### 仓库

`GET /api/v1/repos` 列出配置的仓库及索引状态：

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

### 应用

`GET /api/v1/apps[?rescan=1]` 列出从 artifacts 目录扫描到的应用。
`rescan=1` 会先同步重新扫描再返回。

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

`POST /api/v1/rescan` 启动后台扫描，返回 `202 {"job_id":"..."}` 和
`Location: /api/v1/jobs/{id}`。

`GET /api/v1/apps/{appid}` 返回单个应用详情：`appid`、`name`、`has_metadata`、
`metadata_ok`、`metadata_error`、完整 `metadata` 对象（见下）、`status`、扫描到的
`apks`（字段同预览中的 APK）、已发布 `versions`（`version_code`、`version_name`、
`file_name`、`sha256`、`size`、`signer`、`added`）以及
`latest_published_version_code`。应用不存在返回 `404 app_not_found`；appid 非法返回
`400 invalid_argument`。

### Metadata

`GET /api/v1/apps/{appid}/metadata` 返回解析后的 `metadata/<appid>.yml`：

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

用 JSON body 修改 metadata 字段。只修改出现的字段；其余 YAML 内容（`Builds`、
`Binaries`、`AllowedAPKSigningKeys` 及未知键）由 PyYAML 重写整个文档时保留
（不保留注释和字段顺序）。字段设为 `null` 或 `""` 表示清除。

支持的字段：`name`、`summary`、`description`、`license`、`categories`（字符串数组、
逗号/换行分隔字符串，或 `null` 清除）、`source_code`、`issue_tracker`、`website`、
`author_name`、`version_code`（非负整数）、`version_name`。对于新应用，如果 body
中没有 `version_code`，会用最新扫描 APK 的 `versionCode`（以及未提供时的
`versionName`）创建 `Builds` 条目。对已有 metadata，只给 `version_name` 不给
`version_code` 时会更新当前构建（或最新的 `Builds` 条目）。

响应为更新后的 metadata 对象（结构同 `GET`）。类型错误返回
`400 invalid_argument`；保存失败返回 `500 metadata_save_failed`；应用不存在返回
`404 app_not_found`。

`POST /api/v1/apps/{appid}/metadata`

`Content-Type: multipart/form-data` 上传原始 YAML 文件，单文件字段名可为 `file` 或
`files`。限制：仅一个文件，最大 1 MiB（`413 metadata_too_large`）。服务端先校验
顶层是 YAML mapping，再原子替换 `metadata/<appid>.yml`（原样保留上传内容）。YAML
非法或非 mapping 返回 `400 invalid_metadata`（原文件不变）；缺少文件返回
`400 no_files`；多于一个文件返回 `400 invalid_argument`。响应为解析后的 metadata
对象。

### 上传

`POST /api/v1/uploads`

`multipart/form-data`，一个或多个名为 `files` 的部分。请求体总大小受
`limits.max_upload_bytes` 限制（超限 `413 upload_too_large`），文件数量受
`limits.max_files` 限制（超限 `400 too_many_files`）。文件保存在
`<cache>/web-uploads/<upload_id>/`，后台用 androguard 解析。

立即返回 `202`：

```json
{"upload_id": "up-1", "job_id": "job-1", "status": "scanning"}
```

`Location: /api/v1/jobs/job-1`。

`GET /api/v1/uploads` 按时间倒序列出上传：

```json
{"uploads": [{"id": "up-1", "created_at": "...", "status": "scanning", "error": "", "bytes": 12345, "files": 1, "apks": 0}]}
```

`GET /api/v1/uploads/{id}` 返回摘要（`id`、`created_at`、`status`、`error`、
`bytes`、`files` 数量）以及解析后的文件列表和可用 APK。注意此响应中 `files` 和
`apks` 是数组（摘要里的 `files` 整数被数组替换）：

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

状态值：`scanning`、`ready`、`failed`（没有可用 APK，`error` 说明原因）、
`published`（已通过预览发布）。

### 预览

预览捕获创建时刻的输入快照（metadata、仓库状态、APK）、检查、preflight、索引差量
和发布计划。创建 1 小时后过期；成功开始发布时被消费。

APK 对象和 issue 对象在各端点间共用：

```json
{"severity": "warn", "code": "file_name", "message": "...", "detail": "", "file": "...", "suggestion": ""}
```

`suggestion` 为阻塞项（`severity == "block"`）提供本地化的可执行修复建议，其他
级别为空字符串。

创建预览：

- `POST /api/v1/apps/{appid}/previews` — body 为 `{}` 或
  `{"version_code": N}`，选择最新扫描 APK 或 artifacts 目录中的指定版本。错误：
  `404 app_not_found`、`404 version_not_found`。
- `POST /api/v1/uploads/{upload_id}/previews` — body 为 `{}` 或
  `{"appid": "org.example.app"}` / `{"appids": ["a", "b"]}`。空 body 表示预览上传
  中所有可用 APK。错误：`404 upload_not_found`、`409 upload_not_ready`（仍在扫描）、
  `422 upload_failed`、请求的 appid 都不在上传中时 `404 app_not_found`、
  `422 no_apks_selected`。
- `POST /api/v1/previews` — body 必须且只能包含 `upload_id`（可附带
  `appid`/`appids`）、`appid`（字符串）或 `appids`（数组）之一，引用 artifacts
  目录中的应用。空 body 仅在报错场景允许；缺少 `upload_id`/`appid`/`appids` 返回
  `400 invalid_argument`。

全部返回 `201 Created`、`Location: /api/v1/previews/{preview_id}`：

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

- `blocked` 为 true：存在 Block 级检查或 preflight 问题、发布计划不可行，或需要
  同版本替换但 `allow_replace=false`。
- `needs_ack` 为 true：存在需要确认的警告。
- `replace` 为 true：计划替换已发布版本；发布确认时必须在 `typed` 中输入
  `confirm_text`（仓库名）。
- `warnings` 为去重后的警告消息。
- `removals` 为发布前需要移除的仓库内重复 APK 路径（与所选 APK 字节完全相同的旧文件）；它们会在失败时从备份恢复。若仓库中已有同哈希 APK（例如旧的 `<appid>_<versionCode>_<signer>.apk`），`copies` 中不会再次复制该 APK。
- `full_repo_update` 恒为 `true`：`fdroid update` 重建整个仓库索引；`diff` 展示本次
  加入仓库的变更，发布后 `verify` 核对整个仓库。

`GET /api/v1/previews` 按时间倒序列出未过期预览摘要（`id`、`upload_id`、`appid`、
`created_at`、`expires_at`、`blocked`、`needs_ack`、`replace`），并清理过期预览。
`GET /api/v1/previews/{id}` 返回完整预览对象；未知或过期返回 `404 preview_not_found`。

`POST /api/v1/previews/{id}/publish`

Body `{ "ack": true|false, "typed": "spark" }`（都可选，默认 `ack=false`、
`typed=""`）。按以下顺序校验：

1. 未知/过期预览 → `404 preview_not_found`。
2. 被阻塞 → `409 preview_blocked`，`details.preview_id`。
3. `needs_ack=true` 且 `!ack` → `422 ack_required`。
4. `replace=true` 且 `typed != confirm_text` → `422 confirmation_required`，
   `details.required` 为仓库名。
5. 已有发布任务运行中 → `409 publish_in_progress`。

第 2–5 步失败**不会消费预览**。成功后删除预览并启动发布任务：

```json
{"job_id": "job-2", "upload_id": "up-1", "preview_id": "pv-1"}
```

`202 Accepted`，`Location: /api/v1/jobs/job-2`。同一时间只允许一个发布任务；该任务
执行与 CLI/TUI/HTML 相同的快照发布流程（备份、回滚、完整仓库 `fdroid update`、
发布后校验整个索引）。成功后关联的上传状态变为 `published`。

### 任务

`GET /api/v1/jobs` 按时间倒序列出任务：

```json
{"jobs": [{"id": "job-2", "kind": "publish", "state": "running", "progress": 0,
           "error": "", "created_at": "...", "appid": "org.example.app",
           "upload_id": "up-1", "result": {"url": "/api/v1/uploads/up-1", "upload_id": "up-1"}}]}
```

`kind` 为 `publish`、`upload`、`rescan`（`metadata` 为保留值）。`state` 为
`running`、`done` 或 `failed`。没有结果 URL 时 `result` 为 `null`。最多保留 100 个
任务，较早完成的任务会被清理。

`GET /api/v1/jobs/{id}` 返回摘要及：

- `log`：任务输出，仅保留末尾 64 KiB；截断时以 `…\n` 开头并在 UTF-8 字符边界截断。
- `log_bytes`：截断前日志总字节数（内部上限 2 MiB）。
- `log_truncated`：是否应用了 64 KiB 尾部截断。
- `rolled_back`：失败的发布是否恢复了原仓库。
- `ok`：任务是否成功完成。
- `verify`：发布后校验 issue 数组。

未知 id 返回 `404 job_not_found`。
