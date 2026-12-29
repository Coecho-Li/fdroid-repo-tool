# fdroid-repo-tool

版本：**0.3.0**

F-Droid 仓库的**发布前置闸门**：扫描 APK 产物目录 → 校验 APK 与 `metadata/` → 预检 fdroidserver 工作目录 → 预览 `index-v2.json` 变更 → 确认 → 按需生成 metadata 骨架/图标 → 执行 `fdroid update` → 发布后回读索引核对。

TUI 基于 FTXUI，配置用 TOML（默认 `~/.config/fdroid-repo-tool/config.toml`），界面内置英文源与中文（**en-US / zh-CN**），并通过 `po/*.po` 动态加载其他语言（Weblate 管理，见 [`docs/translating.md`](docs/translating.md)）；同时提供可脚本化的 `scan` / `check` / `release` / `verify` 命令。另有本地 Web UI（`fdroid-repo-tool web`）、版本化的 `/api/v1` JSON API、以及独立命令行客户端 `fdroid-repo-client`（独立 deb 包，支持交互选择器、后台任务日志、桌面通知与 shell 补全）。文档见 [`docs/api-v1.zh-CN.md`](docs/api-v1.zh-CN.md)（[English](docs/api-v1.md)）和 [`docs/client.md`](docs/client.md)（[English](docs/client.en.md)）。

---

## 1. 为什么需要它

`fdroid update` 会直接改写仓库索引；APK 签名、版本回退、metadata 缺失这些问题往往在索引已经发布之后才被发现。这个工具把检查前移：

| 规则 | 默认级别 |
|---|---|
| APK 能读出包名与 `versionCode` | 阻塞 |
| 包名符合 Android application id 形式 | 阻塞 |
| APK 签名有效（`apksigner verify`） | 阻塞 |
| 未签名 APK | 阻塞（policy `unsigned_apk = "sign"` 时交给 `fdroid publish` 签名） |
| 新 APK 的签名证书与已发布版本一致，或出现在 `AllowedAPKSigningKeys` | 阻塞 |
| 同一版号 `versionCode` 内容不同（重复/替换） | 阻塞（`allow_replace = true` 时降为警告） |
| `versionCode` 低于已发布的最新版 | 阻塞 |
| `debuggable` / `testOnly` | 阻塞 |
| 文件名不是 `包名_versionCode.apk` | 警告（发布时会改成规范名） |
| `targetSdk < 23` 或未声明 `targetSdk` | 警告 |
| `targetSdk >= 30` 却没有 v2 签名 | 警告 |
| `metadata/<appid>.yml` 缺失/无法解析 | 阻塞 |
| metadata 缺少 `Name`/`Summary`/`Description`/`License`/`Categories` | 警告 |
| 找不到与 `versionCode` 匹配的 `Builds` 条目 | 警告（未签名 APK 需要它才能 `fdroid publish`，此时阻塞） |
| `Builds` 条目 `disable: true` | 阻塞 |
| metadata 的 `versionName` 与 APK 不一致 | 警告 |
| 同一次发布包含同一应用的多个版本 | 警告 |

预检还会检查（“发布前就知道会不会炸”）：

- `fdroid`、`apksigner`、`python3`、`java`、`keytool` 与 `jarsigner` 是否存在，PyYAML 是否可用；启用 `auto_icon` 时检查 Pillow（`python3-pil`）和可选的 CairoSVG（`python3-cairosvg`）
- `config.yml` 是否可解析；`repo_url` 是否仍为示例值、是否以 `/repo` 结尾；自定义 `config` 路径不在仓库目录时给出提示（`fdroid update` 读取的是仓库目录里的 `config.yml`）
- `repo_keyalias` / `repo_pubkey`、`keystorepass` 是否配置；keystore 是否存在、权限是否过宽；keystore 缺失时提示先运行 `fdroid update --create-key`
- `repo/`、`metadata/` 是否可写，剩余空间是否足够（APK 总量 × 1.5 + 8 MiB）
- 索引文件是否存在、为普通文件且可读；仓库锁在发布开始时获取，冲突时报错。

## 2. 工作方式

```text
产物目录（*.apk，默认向下 3 层）
   │  scan：androguard 读清单 + apksigner 验证签名，按包名分组
   ▼
APK 快照（复制到缓存并按 <appid>_<versionCode>.apk 重命名，构建目录随后变化也不影响发布）
   │  check：规则校验 + metadata 解析 + 与 index-v2.json 对比
   ▼
变更预览（repo → app → version → file/index 树，只读）
   │  preflight：fdroidserver 配置、密钥库、权限、空间
   ▼
确认 ──► 备份索引与 diff ──► 复制 APK 到 repo/ ──► 按需生成 metadata 骨架与 en-US/icon.png
   │                                                    │
   │                                                    ▼
   │                                              fdroid update（必要时先 fdroid publish 签名）
   │                                                    │
   └────── 失败则回滚索引/diff/APK 与本次生成的 metadata/图标 ◄──┘
   ▼
verify：回读 index-v2.json、entry.json、entry.jar、diff 与图标，核对文件、SHA-256、签名者、versionName
```

关键安全点：

- **阻塞项附修复建议**：CLI、TUI 的“检查/预检”标签、Web 页面和 `/api/v1` 的 issue 对象都会为阻塞项显示可执行的修复建议（例如如何签名 APK、补 metadata、修正 keystore 或 repo_url）。
- **默认不写仓库**：`scan` / `check` / `verify` 和 TUI 的前四个标签页只读取仓库；只会在 `~/.cache/fdroid-repo-tool/` 写 APK 扫描缓存。
- 发布前把 `index-v2.json`、`index-v1.json`、`index-v1.jar`、`index.jar`、`index.xml`、`index.html`、`index.css`、`index.png`、`*.asc`、`entry.json`、`entry.jar`、`index_unsigned.jar` 以及 `repo/diff/` 备份到缓存目录；任一步失败（包括发布后校验失败）就恢复索引和 diff，并删除本次新增的 APK、metadata 骨架与图标（替换过的 APK 也会还原）。
- 仓库目录使用 `flock` 排他锁，避免两个发布进程同时改 `repo/`。
- 不覆盖已有 `metadata/*.yml`，也不覆盖 `metadata/<appid>/en-US/icon.{png,jpg,jpeg}`；`create_metadata = true` 时只补骨架，`auto_icon = true`（默认）时仅在图标缺失时提取，提取失败只警告不阻塞。
- TUI 发布前必须确认；CLI 非交互发布必须显式 `--yes`。

## 3. 构建

依赖：C++20 编译器、CMake ≥ 3.16、`fdroidserver`、`apksigner`、`python3` + PyYAML + Pillow + androguard、JDK；可选推荐依赖 `python3-cairosvg`（渲染自适应图标 / VectorDrawable 图标，deb 通过 `Recommends` 默认安装）。

Debian trixie / Ubuntu 26.04 resolute（CI 只在 `debian:trixie` 中构建一套共享包，并在两个发行版中校验依赖；只发布一个 tar，便于 reprepro 共享 pool）：

```bash
sudo apt install build-essential cmake libftxui-dev libtomlplusplus-dev fdroidserver apksigner \
                 python3-yaml python3-pil python3-cairosvg androguard default-jdk-headless
cmake -S . -B build
cmake --build build -j
```

如果没有系统 FTXUI/toml++，CMake 会通过 FetchContent 下载固定版本。构建产物包括 `fdroid-repo-tool` 与独立客户端 `fdroid-repo-client`。安装与打包：

```bash
sudo cmake --install build
cmake --build build --target package   # 生成 .deb
scripts/make-release.sh                # 用 debian/ 生成 fdroid-repo-tool 和 fdroid-repo-client 两个 deb、源码包和裸二进制
```

CI 只在 `debian:trixie` 里为 amd64/arm64 各构建一次，随后在 `debian:trixie` 和 `ubuntu:resolute` 容器里用 `apt-get install --dry-run` 解析该 `.deb` 集（含 `fdroid-repo-client`）的依赖；依赖解析不过就不会发布。发布产物只包含一个用于导入 APT 仓库的压缩包（不再单独发布 `.deb` 或裸二进制）：

- `fdroid-repo-tool_<版本>_apt-repo.tar.gz`：包含 amd64 + arm64 `.deb`、源码包、`.buildinfo`、README/LICENSE 和内部 `SHA256SUMS`

另有 `sha256sums.txt` 校验压缩包。同一个包集可直接用于 trixie 和 resolute 的 reprepro 仓库，共享 pool 不会出现同名文件哈希冲突。

## 4. 配置

`fdroid-repo-tool init --base ~/Projects/my-fdroid-repo` 会生成默认配置。也可以复制 [`examples/config.toml`](examples/config.toml)。

```toml
version = 1
default_repo = "spark"

[paths]
artifacts = "~/下载/spark-dev-artifacts"  # APK 产物目录
scan_depth = 3                             # 0 = 不限深度

[policy]
metadata = "error"          # error | warn | ignore
metadata_fields = "warn"
signature = "error"
unsigned_apk = "error"      # "sign" = 允许交给 fdroid publish 签名
signer_mismatch = "error"
downgrade = "error"
duplicate = "error"
debuggable = "error"
file_name = "warn"
target_sdk = "warn"
metadata_build = "warn"
allow_replace = false
create_metadata = false     # true = 缺失 metadata 时从 APK 生成骨架
auto_icon = true            # 缺失图标时从 APK 提取到 metadata/<appid>/en-US/icon.png
refresh_icon = false        # true = 用新 APK 图标覆盖已有 metadata/<appid>/en-US/icon.png

[update]                    # 仅服务端设置；客户端不读取也不传递这些参数
rename_apks = false         # --rename-apks（同时触发完整重扫）
use_date_from_apk = false   # --use-date-from-apk
pretty = false              # --pretty
clean = false               # --clean
resize_icons = false        # 先运行 fdroid update --icons 调整超限仓库图标
allow_disabled_algorithms = false  # --allow-disabled-algorithms
delete_unknown = false      # --delete-unknown（破坏性）

[ui]
detail = "normal"           # summary | normal | full
unchanged_fold = 15
language = "auto"           # auto | en-US | zh-CN | any installed po/<locale>.po tag
show_unchanged = true

[web]
listen = "127.0.0.1:8080"   # 或 "unix:/run/fdroid-repo-tool/web.sock"
max_upload_mb = 256         # multipart 上传总大小上限
max_upload_files = 64       # 单次上传文件数上限

[[repo]]
name = "spark"
base = "~/Projects/spark-fdroid"  # 含 config.yml、metadata/、repo/ 的工作目录
config = "config.yml"
metadata = "metadata"
repo_dir = "repo"
unsigned_dir = "unsigned"
index = "repo/index-v2.json"
```

`create_metadata = true` 时，缺失的 metadata 会先用 APK 的 label、所有同包名 APK 的 `Builds` 和最新 `CurrentVersionCode` 生成骨架（不伪造 Summary/Description/License），发布前仍需人工补齐。`auto_icon = true`（默认）会用 androguard + Pillow 把 APK 图标转成 PNG 写到 `metadata/<appid>/en-US/icon.png`，让 `fdroid update` 生成 `index-v2.json` 的 `metadata.icon`；已有本地化图标时不会覆盖，设置 `refresh_icon = true` 时会用新 APK 图标刷新已有 `icon.png`（`.jpg/.jpeg` 仍保留不覆盖），提取失败或缺少 Pillow 只警告、不阻塞发布。除 PNG/WebP/JPG 位图外，也支持自适应图标 XML 和 VectorDrawable：会解析 `adaptive-icon` 的 background/foreground、`vector` 路径和 `<shape>` 纯色背景，再通过可选的 `python3-cairosvg`（deb `Recommends`，默认安装）渲染为 512×512 PNG；缺少 `python3-cairosvg` 时会明确提示并跳过图标，不会生成只有背景的残缺图标。

`[update]` 中的开关只属于**服务端**配置，会附加到发布流程调用 `fdroid update` 的命令行。`resize_icons` 会先执行一次 `fdroid update --icons`（只调整仓库中超限图标并退出），再执行真正的完整更新；`refresh_icon` 会在复制 APK 前更新 metadata 图标。客户端（`fdroid-repo-client`、`/api/v1` 调用方）不读取、不覆盖这些设置，只接收服务端生成的预览、发布计划和任务。

**完整仓库更新语义**：`fdroid update` 每次都会重建整个仓库索引；发布操作只是先把所选 APK/metadata 加入仓库，然后执行一次完整仓库更新。因此发布后校验会核对索引中的**所有**应用版本与图标（而不只是本次所选 APK），并且带有 `--rename-apks` / `--delete-unknown` 等会改动其他仓库文件的开关时，回滚快照也会保存仓库根目录的 APK/OBB 文件和图标目录。

查找顺序：`--config FILE` → 当前目录 `fdroid-repo.toml` / `fdroid-repo-tool.toml` / `.fdroid-repo.toml` → `$XDG_CONFIG_HOME/fdroid-repo-tool/config.toml`。

### fdroidserver 工作目录

`base` 指向 `fdroid` 命令的工作目录，至少需要：

```text
config.yml
metadata/<appid>.yml
repo/                  # fdroid update 的输出目录
repo/index-v2.json     # 首次发布前可以不存在
```

`config.yml` 必须包含 `repo_url`（以 `/repo` 结尾）、`repo_keyalias`、`keystore`、`keystorepass`、`keydname`。首次建立签名密钥：

```bash
cd ~/Projects/my-fdroid-repo
fdroid update --create-key
```

## 5. 使用

### TUI

```bash
fdroid-repo-tool                      # 使用默认配置
fdroid-repo-tool --config ./fdroid-repo.toml --repo spark
```

标签页：**Sources**（勾选应用）→ **Checks**（规则）→ **Preview**（索引变更）→ **Preflight**（环境）→ **Publish**（确认、日志、校验）→ **Repository**（已发布版本）。

按键：`space` 选择、`a`/`n` 全选/全不选、`r` 重新扫描、`enter` 发布、`u` 显示未变项、`d` 切换明细深度、`1`-`6`/`tab` 切页、`l` 切换语言、`q` 退出。

### Web UI

```bash
fdroid-repo-tool web --config fdroid-repo.toml --repo spark
# 默认监听 http://127.0.0.1:8080/
fdroid-repo-tool web --listen 127.0.0.1:9000
```

页面与路由：

- **Home** `/`：仓库摘要、incoming APK、已发布应用、重新扫描。
- **Sources** `/sources`：列出 artifacts 中的全部 APK 版本，可多选/全选后一次性预览并发布（同一应用可同时选多个版本）。
- **Upload** `/upload`：上传一个或多个 APK（multipart），后台扫描后可直接勾选任意 APK 版本预览和发布；上传文件存放在缓存目录，不必手工复制到 artifacts。
- **Checks** `/checks`、**Preflight** `/preflight`：全局检查与预检结果，包含阻塞项修复建议。
- **Verify** `/verify`：独立核对整个仓库索引、`entry.json`/`entry.jar`、diff、APK 与图标。
- **Repository** `/repo`：已发布应用、版本数、签名者和图标数。
- **New app** `/new`：选择 APK 并填写 `metadata/<appid>.yml` 字段。
- **Publish preview** `/preview/id/<preview_id>`：展示所选 APK、差量、检查项、预检、完整更新说明和发布计划；有警告时需要勾选确认，同版本替换时需输入仓库名确认（`allow_replace=false` 时直接阻塞）。
- **Jobs** `/jobs`：上传/发布任务历史与日志（`/job/<id>`）。
- **Settings** `/settings`：编辑服务端配置（`[policy]`、`[update]`、`[paths]`、`[ui]`、`[web]` 与当前仓库路径；其中 `[ui] language` 仅作为请求未指定语言时的默认回退）、初始化仓库目录（metadata/repo/unsigned）以及运行 `fdroid update --create-key` 创建签名密钥（需要勾选确认，输出显示在页面上）。
- 新建应用只写 F-Droid 的 metadata YAML，不修改 APK 内的 `AndroidManifest.xml`，也不会重新签名 APK。
- 编辑已有应用时会保留 YAML 中的其他字段（`Binaries`、`AllowedAPKSigningKeys`、`Builds` 等）。
- Web UI 与 CLI/TUI 共用 `build_release_inputs()` / `publish_selected()`，规则、锁、备份与回滚行为一致；发布语义是**完整仓库更新**，发布后校验覆盖整个索引。
- 服务端配置（含 `[policy]`、`[update]` 的 `fdroid update` 开关）只由服务端管理，客户端不负责这些设置。
- 服务默认只绑定 `127.0.0.1`，**没有登录或鉴权**；不要直接暴露到公网。需要远程访问时请放在带认证的反向代理后面。
- 输出语言：CLI/TUI 默认跟随 `LANG`/`LC_ALL`/`LANGUAGE`，可用 `--lang zh-CN` 或 `[ui] language = "zh-CN"` 强制。**Web 服务端作为 daemon 运行时语言由请求者决定**：API 客户端会发送 `?lang=`；浏览器按 `?lang=` / 页眉 中文/EN 选择的 cookie / `Accept-Language` 依次协商；只有请求完全未指定语言时才回退到 `[ui] language`（`auto` 回退英文）。页眉语言切换只写请求者自己的 cookie，不修改服务端配置，也不影响其他客户端。可用语言由运行时发现的 `po/*.po` 决定（见 [`docs/translating.md`](docs/translating.md)），Weblate 新增语言后无需重新编译。

#### systemd / socket activation

仓库提供示例 `contrib/systemd/`（安装后在 `/usr/share/doc/fdroid-repo-tool/examples/systemd/`）：

```bash
sudo cp /usr/share/doc/fdroid-repo-tool/examples/systemd/fdroid-repo-tool.{socket,service} /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now fdroid-repo-tool.socket
```

`fdroid-repo-tool.socket` 创建 `/run/fdroid-repo-tool/web.sock`（`fdroid:fdroid`，0660），客户端配置 `server = "unix:/run/fdroid-repo-tool/web.sock"` 并把用户加入 `fdroid` 组即可。程序支持 `LISTEN_FDS` 接管继承的监听 socket，以及 `NOTIFY_SOCKET` 的 `READY=1`/`STOPPING=1`，可按需启动并配合 `Type=notify`。示例 unit 中的运行用户、配置路径和 `ReadWritePaths` 需按实际仓库位置调整；如果不用 `.socket` 激活，也可以直接在 service 中传 `--listen unix:/run/fdroid-repo-tool/web.sock` 由程序自行创建/删除 socket。

### HTTP API 与独立客户端

`fdroid-repo-tool web` 同时提供 `/api/v1` JSON API（详见 [`docs/api-v1.zh-CN.md`](docs/api-v1.zh-CN.md) / [English](docs/api-v1.md)）：服务信息、仓库、应用、metadata 读写、multipart APK 上传与后台扫描、预览与确认门、异步发布任务及日志、rescan。异步操作返回 `202` + `job_id`，错误统一为 `{"error":{"code","message","details?"}}`。

独立客户端 `fdroid-repo-client` 由独立 deb 包提供，不依赖 FTXUI/curl/服务端 Python 运行时，通过 TCP 或 Unix socket 连接服务端（详见 [`docs/client.md`](docs/client.md) / [English](docs/client.en.md)）：

```bash
# 指向 --web 服务端（默认 http://127.0.0.1:8080）
fdroid-repo-client --server http://127.0.0.1:8080 apps
fdroid-repo-client --server unix:/run/fdroid-repo-tool/web.sock info

fdroid-repo-client upload app.apk
fdroid-repo-client preview <upload-id>
fdroid-repo-client --non-interactive publish --preview <preview-id> --ack --typed <仓库名> --yes

fdroid-repo-client metadata edit org.example.app --summary "新简介"
fdroid-repo-client metadata upload org.example.app metadata.yml
fdroid-repo-client job <job-id> --follow
fdroid-repo-client menu   # 或不带参数进入交互菜单；缺 ID 时弹出内联选择器
```

发布前仍需确认：阻塞预览退出码 1；警告需 `--ack`；同版本覆盖需 `--typed <仓库名>`（预览的 `confirm_text`）；最终发布需 `--yes` 或交互确认。`--non-interactive`/`--script` 隐含 `--json` 并禁止任何提示。bash/zsh/fish 补全随包安装。

### 批量命令

```bash
# 只扫描并打印（--json 便于流水线消费）
fdroid-repo-tool scan --config fdroid-repo.toml

# 只做检查和预检；有阻塞项时退出码为 1
fdroid-repo-tool check --config fdroid-repo.toml

# 发布全部扫描到的 APK（CI 中使用 --yes）
fdroid-repo-tool release --config fdroid-repo.toml --all --yes

# 只发布指定 APK
fdroid-repo-tool release --config fdroid-repo.toml \
  --apk spark-client_0.1.0_signed.apk --apk spark-manage_0.1.0_signed.apk --yes

# 先看计划，不写入仓库
fdroid-repo-tool release --config fdroid-repo.toml --all --dry-run

# 发布后独立核对索引
fdroid-repo-tool verify --config fdroid-repo.toml
```

`verify` 除核对 APK 文件/SHA-256/签名者/versionName 外，还校验 `entry.json` 指向的 `index-v2.json` 哈希与大小、`entry.json.diffs` 中的差量、索引路径是否越出仓库目录、`entry.jar` 是否可读/已签名且其中的 `entry.json` 与磁盘文件一致，以及已发布图标的文件和哈希（索引中缺少图标只警告）。

退出码：`0` 成功；`1` 有阻塞项/发布或校验失败；`2` 参数或配置错误、需要确认但未加 `--yes`。

## 6. 测试

```bash
cmake --build build -j
ctest --test-dir build --output-on-failure
```

集成测试需要 `fdroid`、`apksigner`、JDK 和一个真实 APK：

```bash
FRT_TEST_APK=/apks/spark-client_0.1.0_signed.apk \
ctest --test-dir build -R '^integration$' --output-on-failure
```

`integration` 在临时目录创建 `config.yml`、生成仓库密钥、写 metadata，依次执行 `check`、`--dry-run`、`release --yes` 和 `verify`，并直接读取 `index-v2.json` 确认版本、SHA-256 与签名者。

`integration_unsigned` 用 `unzip`/`zip` 去掉 APK 的签名后走 `unsigned_apk = "sign"` 路径：暂存到 `unsigned/`、调用 `fdroid publish` 签名、再 `fdroid update`，最后用 `apksigner` 复核发布文件的签名与索引中的 signer 一致。它额外需要 `zip`、`unzip` 和 androguard。

`integration_prep` 从没有 metadata、也没有本地图标的临时仓库出发，在 `create_metadata = true` / `auto_icon = true` 下发布，断言生成的骨架字段、PNG 图标、`index-v2.json` 的 `metadata.icon`、`entry.json` 哈希与 `entry.jar`；它额外需要 androguard 和 Pillow。没有 `fdroid`、必要 Python 模块或未提供 APK 时集成测试都自动跳过。

`integration_api` 启动临时 `fdroid-repo-tool web`（TCP 与 Unix socket），通过原始 HTTP 和 `fdroid-repo-client` 覆盖 `/api/v1` 约定、错误码、metadata 编辑/上传、APK 上传解析、预览确认门（ack、typed、阻塞）、发布与客户端退出码/JSON 输出；它需要 `fdroid`、`apksigner`、PyYAML、androguard 和一个真实 APK，可用 `keytool`/`apksigner` 生成第二个签名密钥时还会验证同版本替换的确认门。

`client_unit` 覆盖客户端 JSON 构造/序列化、错误信封解析、地址解析和配置文件加载。`completion_smoke` 检查 bash/zsh/fish 补全脚本基本可用。`socket_activation` 检查 `--lang` 在 `--help` 前生效，以及 `LISTEN_FDS` 继承 Unix socket 启动、`/api/v1/health` 响应和不删除 systemd socket 文件的行为。没有 `fdroid`、必要 Python 模块或未提供 APK 时集成测试都自动跳过；也可单独运行：

```bash
FRT_TEST_APK=/apks/app.apk bash tests/integration-unsigned.sh ./build/fdroid-repo-tool
FRT_TEST_APK=/apks/app.apk bash tests/integration-prep.sh ./build/fdroid-repo-tool
FRT_TEST_APK=/apks/app.apk bash tests/integration-api.sh ./build/fdroid-repo-tool ./build/fdroid-repo-client
```

## 7. 已知边界

- 不替代 `fdroid build`，只处理已经构建好的 APK。
- 不做 APK 内容重签名（`unsigned_apk = "sign"` 时由 `fdroid publish` 完成，并要求 metadata 有匹配的 `Builds` 条目）。
- Web 服务与 API 没有用户系统、鉴权或 TLS，只适合单机管理；远程部署需自行加反向代理和认证。
- Web UI / `metadata edit` 保存 metadata 时用 PyYAML 重写整个文件：字段值会保留，但注释和字段顺序不会保留；`metadata upload` 保留上传文件原文。
- 客户端/服务端职责：仓库路径、策略、`fdroid update` 参数（`[update]`）、Web 监听和密钥/仓库初始化等属于服务端设置，由服务端配置文件、Web Settings 或运维命令管理；`fdroid-repo-client` 只连接服务端并展示/确认服务端生成的预览与任务，不读取也不发送 `fdroid update` 参数。服务端作为 daemon 运行时语言完全按请求者协商（`?lang=` / `Accept-Language` / cookie），不依赖 daemon 进程的 locale。
- `fdroid update` 总是执行完整仓库更新（重建所有应用索引），不是只更新单个 APK；预览展示的是本次加入仓库的变更，发布后校验与回滚按完整仓库语义处理。
- 不负责 nginx/HTTP 部署与 `repo_url` 可达性验证。
- 索引签名失败、仓库镜像同步等 fdroidserver 内部行为仍以 `fdroid update` 输出为准。
- 回滚覆盖索引产物（含 `index.html`/`index.css`/`index.png`）、`repo/diff`、本次复制的 APK 以及本次生成的 metadata 骨架/图标；`fdroid update` 生成的其他派生文件（如按应用缓存的图标副本）不会逐一删除，但恢复后的索引不会再引用它们。
- `auto_icon` 依赖 androguard 与 Pillow；资源混淆严重或没有位图图标的 APK 可能提取失败，此时只警告并继续发布，也不会覆盖已有图标。
