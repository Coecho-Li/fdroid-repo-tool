# fdroid-repo-tool

版本：**0.1.1**

F-Droid 仓库的**发布前置闸门**：扫描 APK 产物目录 → 校验 APK 与 `metadata/` → 预检 fdroidserver 工作目录 → 预览 `index-v2.json` 变更 → 确认 → 执行 `fdroid update` → 发布后回读索引核对。

TUI 基于 FTXUI，配置用 TOML（默认 `~/.config/fdroid-repo-tool/config.toml`），界面支持 **zh-CN / en-US**，同时提供可脚本化的 `scan` / `check` / `release` / `verify` 命令。另有本地 Web UI（`fdroid-repo-tool web`），可在浏览器里新建应用、编辑 F-Droid metadata 并发布。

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

- `fdroid`、`apksigner`、`python3`、`java` 是否存在，PyYAML 是否可用
- `config.yml` 是否可解析；`repo_url` 是否仍为示例值、是否以 `/repo` 结尾
- `repo_keyalias` / `repo_pubkey`、`keystorepass` 是否配置；keystore 是否存在、权限是否过宽
- `repo/`、`metadata/` 是否可写，剩余空间是否足够（APK 总量 × 1.5 + 8 MiB）
- 索引文件是否可读；同一时刻是否已有另一个进程持有仓库锁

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
确认 ──► 备份旧索引 ──► 复制 APK 到 repo/ ──► fdroid update（必要时先 fdroid publish 签名）
   │                                                      │
   └──────────── 失败则回滚索引与 APK ◄──────────────────┘
   ▼
verify：回读 index-v2.json，核对文件、SHA-256、签名者、versionName
```

关键安全点：

- **默认不写仓库**：`scan` / `check` / `verify` 和 TUI 的前四个标签页只读取仓库；只会在 `~/.cache/fdroid-repo-tool/` 写 APK 扫描缓存。
- 发布前把 `index-v2.json`、`index-v1.jar`、`index.xml` 备份到缓存目录；任一步失败就恢复索引并删除本次新增的 APK（替换过的 APK 也会还原）。
- 仓库目录使用 `flock` 排他锁，避免两个发布进程同时改 `repo/`。
- 不覆盖已有 `metadata/*.yml`；`create_metadata = true` 时只写骨架文件。
- TUI 发布前必须确认；CLI 非交互发布必须显式 `--yes`。

## 3. 构建

依赖：C++20 编译器、CMake ≥ 3.16、`fdroidserver`、`apksigner`、`python3` + PyYAML + androguard、JDK。

Debian trixie / Ubuntu 26.04（`androguard` 在两边同名，同一个 deb 可直接安装）：

```bash
sudo apt install build-essential cmake libftxui-dev fdroidserver apksigner \
                 python3-yaml androguard default-jdk-headless
cmake -S . -B build
cmake --build build -j
```

如果没有系统 FTXUI/toml++，CMake 会通过 FetchContent 下载固定版本。安装与打包：

```bash
sudo cmake --install build
cmake --build build --target package   # 生成 .deb
```

CI 在 `debian:trixie` 里为 amd64/arm64 各构建一次，然后在 `debian:trixie` 和 `ubuntu:resolute` 容器里用 `apt-get install --dry-run` 解析同一份 deb 的依赖；依赖解析不过就不会发布。导入仓库用的合集是 `fdroid-repo-tool_<版本>_apt-repo.tar.gz`，Debian 与 Ubuntu 共用，不需要按发行版分开发包。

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
create_metadata = false

[ui]
detail = "normal"           # summary | normal | full
unchanged_fold = 15
language = "auto"           # auto | en-US | zh-CN
show_unchanged = true

[[repo]]
name = "spark"
base = "~/Projects/spark-fdroid"  # 含 config.yml、metadata/、repo/ 的工作目录
config = "config.yml"
metadata = "metadata"
repo_dir = "repo"
unsigned_dir = "unsigned"
index = "repo/index-v2.json"
```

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

页面流程：主页列出产物目录中的 APK（含与仓库对比后的新增/升级/相同状态）和已发布应用 → **New app** 选择 APK 并填写 `metadata/<appid>.yml` 的字段（Name、Summary、Description、License、Categories、SourceCode 等）→ 保存后进入 **Publish preview**，展示差量、检查项、预检和发布计划 → **Publish now** 后台执行同一套快照、备份、`fdroid update`、校验流程，日志在任务页自动刷新。

- 新建应用只写 F-Droid 的 metadata YAML，不修改 APK 内的 `AndroidManifest.xml`，也不会重新签名 APK。
- 编辑已有应用时会保留 YAML 中的其他字段（`Binaries`、`AllowedAPKSigningKeys`、`Builds` 等）。
- Web UI 与 CLI/TUI 共用 `build_release_inputs()` / `publish_selected()`，规则、锁、备份与回滚行为一致。
- 服务默认只绑定 `127.0.0.1`，**没有登录或鉴权**；不要直接暴露到公网。需要远程访问时请放在带认证的反向代理后面。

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

退出码：`0` 成功；`1` 有阻塞项/发布或校验失败；`2` 参数或配置错误、需要确认但未加 `--yes`。

## 6. 测试

```bash
cmake --build build -j
ctest --test-dir build --output-on-failure
```

集成测试需要 `fdroid`、`apksigner`、JDK 和一个真实 APK：

```bash
FRT_TEST_APK=/apks/spark-client_0.1.0_signed.apk \
ctest --test-dir build -R integration --output-on-failure
```

`integration` 在临时目录创建 `config.yml`、生成仓库密钥、写 metadata，依次执行 `check`、`--dry-run`、`release --yes` 和 `verify`，并直接读取 `index-v2.json` 确认版本、SHA-256 与签名者。

`integration_unsigned` 用 `unzip`/`zip` 去掉 APK 的签名后走 `unsigned_apk = "sign"` 路径：暂存到 `unsigned/`、调用 `fdroid publish` 签名、再 `fdroid update`，最后用 `apksigner` 复核发布文件的签名与索引中的 signer 一致。它额外需要 `zip`、`unzip` 和 androguard。没有 `fdroid` 或未提供 APK 时两个测试都自动跳过；也可单独运行：

```bash
FRT_TEST_APK=/apks/app.apk bash tests/integration-unsigned.sh ./build/fdroid-repo-tool
```

## 7. 已知边界

- 不替代 `fdroid build`，只处理已经构建好的 APK。
- 不做 APK 内容重签名（`unsigned_apk = "sign"` 时由 `fdroid publish` 完成，并要求 metadata 有匹配的 `Builds` 条目）。
- Web UI 不提供 APK 上传：APK 需先放进配置的产物目录，页面负责扫描、新建/编辑 metadata 和发布。
- Web UI 没有用户系统、CSRF 防护或 TLS，只适合单机管理；远程部署需自行加反向代理和认证。
- Web UI 保存 metadata 时用 PyYAML 重写整个文件：字段值会保留，但注释和字段顺序不会保留。
- 不负责 nginx/HTTP 部署与 `repo_url` 可达性验证。
- 索引签名失败、仓库镜像同步等 fdroidserver 内部行为仍以 `fdroid update` 输出为准。
- 回滚只覆盖索引与本次复制的 APK；`fdroid update` 生成的图标、截图等派生产物不会逐一还原。
