# fdroid-repo-client

English version: [`client.en.md`](client.en.md)

`fdroid-repo-client` 是 `fdroid-repo-tool --web` 的独立 Linux 命令行客户端，
直接调用 [`/api/v1`](api-v1.md)。它不依赖 FTXUI、浏览器、`curl` 或服务端的
Python 运行时，通过普通 TCP（`http://`，可选反向代理路径前缀）或 Unix socket
连接服务端；认证沿用部署边界，客户端本身不保存认证信息。

**职责边界**：客户端只负责调用 `/api/v1`（上传、预览、确认、发布、查看任务）并
展示服务端返回的结果。客户端按自己的 `--lang` / 配置文件 `language` 输出界面
文案，并在 API 请求中附加 `lang=<code>`（如 `zh-CN`、`en-US` 或其他已安装的 PO 语言），让服务端返回对应语言的 issue
消息与修复建议；服务端 daemon 不依赖自身 locale。仓库路径、检查策略、`fdroid update` 参数（`[update]`，例如
`--rename-apks`、`--clean`、`--icons` 等）、`auto_icon`/`refresh_icon`、Web 监听和
签名密钥都属于服务端设置，客户端不读取、不配置也不传递这些参数。发布语义是完整
仓库更新，发布后校验由服务端对整个仓库执行。

## 安装与连接

客户端由独立的 `fdroid-repo-client` deb 包提供（`/usr/bin/fdroid-repo-client`），
可以只安装客户端而不安装服务端。没有新增运行时库依赖（TOML 解析器已静态链接）；
桌面通知使用可选的 `notify-send`（Debian/Ubuntu 的 `libnotify-bin`），找不到时会
静默跳过。

服务端地址按以下优先级解析：

1. `--server <url>`（`-s`）
2. 环境变量 `FDROID_REPO_SERVER`（兼容 `FRT_SERVER`）
3. 客户端配置文件中的 `server`
4. 默认 `http://127.0.0.1:8080`

支持 `http://host[:port][/prefix]`、IPv6 `http://[::1]:8080` 和
`unix:/run/fdroid-repo-tool/web.sock`。当前不支持直接连接 `https://`；
需要 TLS 时请通过本机反向代理或 Unix socket 转发。

客户端配置文件默认为
`${XDG_CONFIG_HOME:-~/.config}/fdroid-repo-tool/client.toml`（可用
`--config` / `-c` 或环境变量 `FDROID_REPO_CLIENT_CONFIG` 覆盖），全部字段可选。
配置文件不存在时使用默认值；显式指定的路径或环境变量指向的文件不存在则是配置错误。
deb 包内提供示例文件
`/usr/share/doc/fdroid-repo-client/examples/client.toml`：

```bash
mkdir -p ~/.config/fdroid-repo-tool
cp /usr/share/doc/fdroid-repo-client/examples/client.toml ~/.config/fdroid-repo-tool/client.toml
```

示例内容：

```toml
[client]
server = "http://127.0.0.1:8080"
language = "auto"         # 输出语言: auto / en-US / zh-CN / 任一已安装的 PO 语言
notify = true             # 是否发送桌面通知
show_unchanged = false    # 预览变更树是否显示未变更项
```

`server` 和 `language` 也可以写在顶层（无 `[client]` 段）。输出语言默认跟随
`LANGUAGE`/`LC_ALL`/`LANG`（中文 locale 自动使用中文），也可用
`--lang <code>|auto` 或配置文件的 `language` 覆盖（可用语言由运行时发现的 `po/*.po` 决定）；帮助、交互提示、错误和
表格会保持一致。

## Shell 自动补全

deb 包会自动安装 bash、zsh、fish 补全文件，重开 shell 即可使用：

```text
/usr/share/bash-completion/completions/fdroid-repo-client
/usr/share/zsh/vendor-completions/_fdroid-repo-client
/usr/share/fish/vendor_completions.d/fdroid-repo-client.fish
```

服务端包同样提供 `fdroid-repo-tool` 的补全文件。补全覆盖全局选项、命令、子命令、
`help <command>`、`--config` 文件路径、`--lang` 取值，以及 upload/publish/metadata
upload 的文件补全。

## 全局选项

```text
-s, --server <url>     服务端地址（http:// 或 unix:）
-c, --config <path>    客户端配置文件
    --lang <code>      输出语言: auto 或已安装的 PO 语言（如 zh-CN、en-US）
    --json             在 stdout 输出单个 JSON 文档（错误 JSON 写入 stderr）
    --no-notify        禁用桌面通知
-q, --quiet            不输出上传/任务进度和流式日志
    --non-interactive  脚本模式（别名 --script）：隐含 --json、绝不读取 stdin
                       或弹出提示；确认必须全部显式传参，失败立即非零退出
    --show-unchanged   显示预览变更树中的未变更项
-V, --version          显示版本
-h, --help             显示帮助；也可用 `fdroid-repo-client help <command>`
```

## 常用命令

```bash
# 服务、仓库和应用
fdroid-repo-client info
fdroid-repo-client repos
fdroid-repo-client apps
fdroid-repo-client app [appid]

# 上传并等待后台 APK 解析
fdroid-repo-client upload <file.apk>...
fdroid-repo-client uploads
fdroid-repo-client upload-show [upload-id]

# 预览并发布
fdroid-repo-client preview [upload-id] [--app <appid> | --appids a,b]
fdroid-repo-client preview --app <appid> [--version-code N]
fdroid-repo-client preview show [preview-id]
fdroid-repo-client publish [--ack] [--typed <text>] [--yes] [--dry-run] <file.apk>...
fdroid-repo-client publish --upload <upload-id> [options]
fdroid-repo-client publish --preview <preview-id> [options]
fdroid-repo-client publish --app <appid> [options]

# 任务
fdroid-repo-client job [job-id] [--follow]

# metadata
fdroid-repo-client metadata show [appid]
fdroid-repo-client metadata edit <appid> [--name V] [--summary V] [--description V]
    [--license V] [--categories a,b] [--source-code URL] [--issue-tracker URL]
    [--website URL] [--author-name V] [--version-code N] [--version-name V]
fdroid-repo-client metadata upload <appid> <file.yml>
```

### 交互模式

默认是交互式、人类可读输出。直接运行 `fdroid-repo-client` 会打开交互菜单；
也可以在具体命令中省略 ID 或参数，客户端会从服务端读取可选项并显示**行内选择
列表**（不是全屏 TUI）：用 `↑/↓` 移动、`Enter` 确认，直接输入文字可实时筛选，
多选列表用`空格`勾选；直接输入编号后回车仍作为 fallback。这样可以免去手工查询
和复制 `upload_id`、`preview_id`、`job_id` 或 `appid`：

- `app`、`upload-show`、`preview`、`publish`、`job`、`metadata show|edit|upload`：
  省略目标时选择应用/上传/预览/任务。
- `upload`、`publish <文件>`：缺文件时可输入空格分隔的文件路径。
- `publish` 未给 `--upload`/`--preview`/`--app` 或文件时，先询问发布方式。
- `preview <upload-id>`、`publish --upload <id>`：上传包含多个 APK 且未指定
  `--app`/`--appids` 时，弹出多选列表选择要预览/发布的应用。
- `metadata edit` 未传任何字段时，逐个字段提示当前值并只提交修改过的字段。

需要在脚本/CI 中运行时加 `--non-interactive`（别名 `--script`）：它隐含 `--json`，
所有进度和提示关闭，输出为机器可解析的 JSON，任何错误都会立即以非零退出码返回。
单独传 `--json` 也可在交互式运行中只让 stdout 输出 JSON（提示仍写 stderr）。

### 发布确认

`publish` 的处理顺序：

- 阻塞的预览（`blocked=true`）直接以退出码 1 结束，不发布；`--dry-run` 只创建并
  显示预览（JSON 模式下输出预览对象）并返回 0。
- 需要警告确认（`needs_ack=true`）时，交互终端会提示确认；非交互必须加 `--ack`，
  否则退出码 2（`ack_required`）。
- 同版本覆盖（`replace=true`，且服务端 `allow_replace=false` 时为阻塞）时，交互
  终端要求输入预览的 `confirm_text`（即仓库名）；非交互必须用
  `--typed <仓库名>`，否则退出码 2（`confirmation_required`）。
- 最后还需要发布确认；交互终端会询问，非交互必须加 `--yes`。`--ack`/`--typed`
  不会被 `--yes` 自动补全，避免非交互误发布。
- 被拒绝的确认不会消费服务端预览。

脚本模式发布示例：

```bash
fdroid-repo-client --non-interactive publish --upload <upload-id> \
  --ack --typed spark --yes
```

`metadata edit` 会先 `GET` 现有 metadata，只提交命令行传入的字段；未编辑的
`Builds`、`Binaries`、`AllowedAPKSigningKeys` 等保持不变。`metadata upload` 上传
单个 YAML 文件，服务端校验顶层为 mapping 后原子替换；非法 YAML 返回
`invalid_metadata` 且不修改原文件。

### 通知与任务日志

`upload`、`publish` 会轮询异步任务并在终端显示日志（`--quiet` 或 `--json`
关闭进度和流式日志）。`publish` 完成/失败、`metadata edit|upload` 成功时调用
`notify-send -a fdroid-repo-client` 发送桌面通知；`--no-notify` 或配置
`notify = false` 可关闭。

## 退出码

| 码 | 含义 |
|---|---|
| 0 | 成功 |
| 1 | 预览被阻塞 |
| 2 | 需要确认或已取消（`--ack`/`--typed`/`--yes` 缺失或交互拒绝） |
| 3 | 配置错误（配置文件、服务端地址、语言） |
| 4 | 用法错误 |
| 5 | API 请求或后台任务失败 |
| 6 | 网络或协议错误 |

## JSON 模式

`--json` 时成功结果在 stdout 输出一个 JSON 对象（服务端原始响应或包含
`upload`/`job`、`preview_id`/`job` 等字段的汇总）；错误在 stderr 输出统一的
错误信封：

```json
{"error":{"code":"ack_required","message":"...","status":422}}
```

`status` 仅在错误对应 HTTP 响应时出现。`--non-interactive` 隐含 `--json`。
